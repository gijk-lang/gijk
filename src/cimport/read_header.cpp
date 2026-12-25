#include "cimport/read_header.hpp"

#include "cimport/libclang.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

namespace gijk {
namespace {

std::string text(CXString s) {
    const char* c = lib().getCString(s);
    std::string out = c == nullptr ? "" : c;
    lib().disposeString(s);
    return out;
}

template <class F> void each_child(CXCursor c, F f) {
    lib().visitChildren(
        c,
        [](CXCursor child, CXCursor, CXClientData data) {
            (*static_cast<F*>(data))(child);
            return CXChildVisit_Continue;
        },
        &f);
}

// A name that Gijk can use. Its reserved words get a "_".
std::string gijk_name(const std::string& name) {
    static constexpr std::array kWords = std::to_array<std::string_view>({
        "and", "any", "break", "catch", "comptime", "continue", "contract", "else", "enum", "extern", "false", "fn", "for", "from", "if",
        "import", "in", "inout", "let", "match", "none", "not", "or", "parallel", "pub", "region", "return", "struct", "true", "try",
        "using", "var", "view", "while", "with"});
    static_assert(std::is_sorted(kWords.begin(), kWords.end()));
    return std::binary_search(kWords.begin(), kWords.end(), name) ? name + '_' : name;
}

bool is_utf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const std::size_t more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 9;
        if (more == 9 || i + more >= s.size() + (more == 0 ? 1 : 0)) return false;
        for (std::size_t k = 1; k <= more; ++k)
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        i += more + 1;
    }
    return true;
}

struct Unit {
    CXIndex index = lib().found ? lib().createIndex(0, 0) : nullptr;
    CXTranslationUnit tu = nullptr;
    Unit() = default;
    Unit(const Unit&) = delete;
    Unit& operator=(const Unit&) = delete;
    ~Unit() {
        if (tu != nullptr) lib().disposeTranslationUnit(tu);
        if (index != nullptr) lib().disposeIndex(index);
    }
    // False when clang could not even start.
    bool parse(const std::string& code, const std::vector<std::string>& flags, unsigned options) {
        CXUnsavedFile file{"gijk_import.c", code.c_str(), static_cast<unsigned long>(code.size())};
        std::vector<const char*> args;
        for (const std::string& f : flags) args.push_back(f.c_str());
        return lib().parseTranslationUnit2(index, "gijk_import.c", args.data(), static_cast<int>(args.size()), &file, 1, options, &tu) == CXError_Success;
    }
    std::vector<std::string> tokens(CXSourceRange range) const {
        CXToken* all = nullptr;
        unsigned n = 0;
        lib().tokenize(tu, range, &all, &n);
        std::vector<std::string> out;
        for (unsigned i = 0; i < n; ++i) out.push_back(text(lib().getTokenSpelling(tu, all[i])));
        lib().disposeTokens(tu, all, n);
        return out;
    }
};

class Reader {
public:
    CHeader run(const std::string& name, const std::string& folder, const std::vector<std::string>& folders) {
        if (!lib().found) {
            out_.error = "gijk needs libclang for this, which comes with clang. On Ubuntu: `sudo apt install libclang-dev`";
            return out_;
        }
        flags_ = {"-std=c2x", "-D_DEFAULT_SOURCE"}; // as gijk_rt.h
        flags_.push_back("-I" + (folder.empty() ? "." : folder));
        for (const std::string& f : folders) flags_.push_back("-I" + f);
#ifdef _WIN32
        // math.h hides M_PI there until it is asked for. And stdbool.h makes `true` the number 1, although C23 has the word itself.
        for (const char* f : {"-D_USE_MATH_DEFINES", "-D_STDBOOL", "-D__bool_true_false_are_defined=1"}) flags_.emplace_back(f);
#endif
#ifdef __APPLE__
        const char* const sdk = std::getenv("SDKROOT");
        flags_.emplace_back("-isysroot");
        flags_.emplace_back(sdk != nullptr ? sdk : "/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk");
#endif
        code_ = "#include \"" + name + "\"\n";
        if (!unit_.parse(code_, flags_, CXTranslationUnit_DetailedPreprocessingRecord | CXTranslationUnit_SkipFunctionBodies)) {
            out_.error = "clang could not start";
            return out_;
        }
        for (unsigned i = 0; i < lib().getNumDiagnostics(unit_.tu); ++i) {
            const CXDiagnostic d = lib().getDiagnostic(unit_.tu, i);
            if (lib().getDiagnosticSeverity(d) >= CXDiagnostic_Error && out_.error.empty()) {
                out_.error = text(lib().getDiagnosticSpelling(d));
                const auto [file, line] = place(lib().getDiagnosticLocation(d));
                if (!file.empty() && file != "gijk_import.c") out_.error += " (" + file + ", line " + std::to_string(line) + ')';
            }
            lib().disposeDiagnostic(d);
        }
        if (!out_.error.empty()) return out_;

        const CXCursor root = lib().getTranslationUnitCursor(unit_.tu);
        each_child(root, [&](CXCursor c) { look(c); });
        for (const CXCursor c : functions_) function(c);
        for (const CXCursor c : records_)
            if (belongs(c) && !text(lib().getCursorSpelling(c)).starts_with('_')) record(lib().getCursorType(c));
        for (const CXCursor c : typedefs_)
            if (belongs(c)) type_name(c);
        for (const CXCursor c : enums_)
            if (belongs(c)) enumeration(c);
        macros();
        std::sort(out_.skipped.begin(), out_.skipped.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
        return std::move(out_);
    }

private:
    static std::pair<std::string, unsigned> place(CXSourceLocation at) {
        CXFile file = nullptr;
        unsigned line = 0;
        lib().getExpansionLocation(at, &file, &line, nullptr, nullptr);
        return {file == nullptr ? "" : text(lib().getFileName(file)), line};
    }
    // Is it from the header itself, or from a file that is a part of it?
    bool belongs(CXCursor c) const { return own_files_.contains(place(lib().getCursorLocation(c)).first); }
    void skip(CXCursor c, const std::string& name, const std::string& why) {
        if (belongs(c) && !name.empty() && name[0] != '_' && told_.insert(name).second) out_.skipped.push_back({name, why});
    }

    void look(CXCursor c) {
        const std::string name = text(lib().getCursorSpelling(c));
        switch (lib().getCursorKind(c)) {
        case CXCursor_InclusionDirective: {
            const CXFile file = lib().getIncludedFile(c);
            if (file == nullptr) return;
            const std::string path = text(lib().getFileName(file));
            const std::vector<std::string> words = unit_.tokens(lib().getCursorExtent(c));
            const bool quoted = words.size() > 2 && words[2][0] == '"';
            const bool first = place(lib().getCursorLocation(c)).first == "gijk_import.c";
            if (first) out_.file = path;
            // The C libraries of Linux and Windows keep the contents of their headers in bits/ and in files such as corecrt_math.h.
            const bool part = quoted || name.starts_with("bits/") || name.starts_with("corecrt_");
            if (first || (belongs(c) && part)) own_files_.insert(path);
            return;
        }
        case CXCursor_MacroDefinition:
            out_.names.insert(name);
            if (lib().Cursor_isMacroFunctionLike(c) == 0) out_.macros.insert(name);
            if (belongs(c)) macros_.push_back(c);
            return;
        case CXCursor_FunctionDecl: functions_.push_back(c); break;
        case CXCursor_StructDecl: case CXCursor_UnionDecl: records_.push_back(c); break;
        case CXCursor_TypedefDecl: typedefs_.push_back(c); break;
        case CXCursor_EnumDecl:
            enums_.push_back(c);
            each_child(c, [&](CXCursor item) { out_.names.insert(text(lib().getCursorSpelling(item))); });
            break;
        case CXCursor_VarDecl: skip(c, name, "it is a variable"); break;
        default: return;
        }
        if (!name.empty()) out_.names.insert(name);
    }

    // The type in Gijk, or nothing. `why` says what is in the way.
    std::optional<std::string> type(CXType t, std::string& why) {
        const CXType plain = lib().getCanonicalType(t);
        const auto number = [&](const char* gijk) -> std::optional<std::string> {
            const std::string name = named(t);
            if (name.empty()) return gijk;
            if (name == "size_t" || name == "uintptr_t") return "usize";
            if (name == "ssize_t" || name == "ptrdiff_t" || name == "intptr_t") return "isize";
            if (name[0] == '_' || (name.ends_with("_t") && (name.starts_with("int") || name.starts_with("uint")))) return gijk;
            alias(name, gijk);
            return name;
        };
        const bool eight = lib().Type_getSizeOf(plain) == 8;
        switch (plain.kind) {
        case CXType_Bool: return "bool";
        case CXType_Char_S: case CXType_Char_U: case CXType_UChar: return number("u8");
        case CXType_SChar: return number("i8");
        case CXType_Short: return number("i16");
        case CXType_UShort: return number("u16");
        case CXType_Int: return number("c_int");
        case CXType_UInt: return number("u32");
        case CXType_Long: case CXType_LongLong: return number(eight ? "i64" : "i32");
        case CXType_ULong: case CXType_ULongLong: return number(eight ? "u64" : "u32");
        case CXType_WChar: return number(lib().Type_getSizeOf(plain) == 2 ? "u16" : "c_int");
        case CXType_Float: return "f32";
        case CXType_Double: return "f64";
        case CXType_Pointer: {
            const CXType to = lib().getPointeeType(plain);
            const bool chars = to.kind == CXType_Char_S || to.kind == CXType_Char_U;
            return chars && lib().isConstQualifiedType(to) != 0 ? "c_str" : "rawptr";
        }
        case CXType_IncompleteArray: return "rawptr"; // of a parameter
        case CXType_Enum: return type(lib().getEnumDeclIntegerType(lib().getTypeDeclaration(plain)), why);
        case CXType_Record: return record(plain, why);
        case CXType_ConstantArray: {
            const long long n = lib().getArraySize(plain);
            const std::optional<std::string> item = type(lib().getArrayElementType(plain), why);
            if (!item) return std::nullopt;
            return '[' + *item + "; " + std::to_string(n) + ']';
        }
        case CXType_LongDouble: why = "Gijk has no number like `long double`"; return std::nullopt;
        case CXType_Int128: case CXType_UInt128: why = "Gijk has no numbers with 128 bits"; return std::nullopt;
        case CXType_Complex: why = "Gijk has no complex numbers"; return std::nullopt;
        default: why = "Gijk has nothing like `" + text(lib().getTypeSpelling(t)) + "`"; return std::nullopt;
        }
    }
    // The name of a typedef, without const.
    static std::string named(CXType t) {
        const CXType bare = lib().getUnqualifiedType(t);
        const CXCursor c = lib().getTypeDeclaration(bare);
        return lib().getCursorKind(c) == CXCursor_TypedefDecl ? text(lib().getCursorSpelling(c)) : "";
    }
    void alias(const std::string& name, const std::string& gijk) {
        if (aliases_.insert(name).second) out_.aliases.emplace_back(name, gijk);
    }

    void function(CXCursor c) {
        const std::string name = text(lib().getCursorSpelling(c));
        if (name.empty() || name[0] == '_') return;
        const CXType t = lib().getCursorType(c);
        CHeader::Function f;
        const int count = lib().Cursor_getNumArguments(c);
        std::set<std::string> taken;
        for (int i = 0; i < count && f.problem.empty(); ++i) {
            const CXCursor p = lib().Cursor_getArgument(c, static_cast<unsigned>(i));
            std::string word = text(lib().getCursorSpelling(p));
            word.erase(0, std::min(word.find_first_not_of('_'), word.size()));
            if (word.empty() || !taken.insert(word).second) word = "arg" + std::to_string(i + 1);
            std::string why;
            // An array as a parameter is a pointer in C.
            const CXType pt = lib().getArgType(t, static_cast<unsigned>(i));
            const std::optional<std::string> gijk = lib().getCanonicalType(pt).kind == CXType_ConstantArray ? "rawptr" : type(pt, why);
            if (gijk) f.params.push_back({gijk_name(word), *gijk});
            else f.problem = why;
        }
        if (lib().isFunctionTypeVariadic(t) != 0)
            f.problem = lib().getCanonicalType(t).kind == CXType_FunctionNoProto ? "the header does not say what it takes" : "it takes any number of values";
        const CXType r = lib().getResultType(t);
        if (f.problem.empty() && lib().getCanonicalType(r).kind != CXType_Void) {
            std::string why;
            const std::optional<std::string> gijk = type(r, why);
            if (gijk) f.result = *gijk;
            else f.problem = why;
        }
        if (!f.problem.empty()) skip(c, name, f.problem);
        out_.functions[name] = std::move(f);
    }

    std::optional<std::string> record(CXType t) {
        std::string why;
        std::optional<std::string> out = record(t, why);
        const CXCursor c = lib().getTypeDeclaration(t);
        if (!out && !lib().Cursor_isNull(c) && lib().isCursorDefinition(c) != 0 && lib().Cursor_isAnonymous(c) == 0) {
            std::string name = text(lib().getCursorSpelling(c));
            if (name.find(' ') != std::string::npos) name.clear(); // "struct (unnamed at ...)"
            skip(c, name, why);
        }
        return out;
    }
    // A struct as a Gijk struct.
    std::optional<std::string> record(CXType t, std::string& why) {
        CXCursor c = lib().getTypeDeclaration(t);
        const std::string key = text(lib().getCursorUSR(c));
        if (const auto it = done_.find(key); it != done_.end()) {
            why = it->second.second;
            return it->second.first;
        }
        const auto no = [&](const std::string& reason) {
            why = reason;
            done_[key] = {std::nullopt, reason};
            return std::nullopt;
        };
        const CXCursor made = lib().getCursorDefinition(c);
        if (lib().Cursor_isNull(made)) return no("only the C library knows what is in it");
        if (lib().getCursorKind(made) == CXCursor_UnionDecl) return no("Gijk has no unions");
        CHeader::Struct s;
        s.c_type = text(lib().getTypeSpelling(t));
        std::string name = s.c_type.starts_with("struct ") ? s.c_type.substr(7) : s.c_type;
        if (name.empty() || name.find_first_of(" (:") != std::string::npos) {
            const auto typedefed = std::find_if(typedefs_.begin(), typedefs_.end(), [&](CXCursor d) {
                return lib().equalTypes(lib().getCanonicalType(lib().getTypedefDeclUnderlyingType(d)), lib().getCanonicalType(t)) != 0;
            });
            if (typedefed == typedefs_.end()) return no("it is a struct without a name");
            name = s.c_type = text(lib().getCursorSpelling(*typedefed));
        }
        s.name = out_.functions.contains(name) || is_function(name) ? "struct_" + name : gijk_name(name);
        done_[key] = {std::nullopt, "it contains itself"};

        std::string problem;
        each_child(made, [&](CXCursor f) {
            const CXCursorKind kind = lib().getCursorKind(f);
            if (!problem.empty() || (kind != CXCursor_FieldDecl && kind != CXCursor_StructDecl && kind != CXCursor_UnionDecl)) return;
            const std::string word = text(lib().getCursorSpelling(f));
            if (kind != CXCursor_FieldDecl) {
                if (lib().Cursor_isAnonymousRecordDecl(f) != 0) problem = "it has a part without a name";
                return;
            }
            if (lib().Cursor_isBitField(f) != 0) {
                problem = "its field `" + word + "` has only some bits";
                return;
            }
            const CXType ft = lib().getCursorType(f);
            std::string reason;
            if (lib().getCanonicalType(ft).kind == CXType_IncompleteArray) reason = "it has no fixed size";
            const std::optional<std::string> gijk = reason.empty() ? type(ft, reason) : std::nullopt;
            if (!gijk) {
                problem = "its field `" + word + "`: " + reason;
                return;
            }
            s.fields.push_back({gijk_name(word), *gijk});
            s.c_fields.push_back(word);
        });
        if (!problem.empty()) return no(problem);
        if (s.fields.empty()) return no("it is empty");
        done_[key] = {s.name, ""};
        const std::string out = s.name;
        out_.structs.push_back(std::move(s));
        return out;
    }
    bool is_function(const std::string& name) const {
        return std::any_of(functions_.begin(), functions_.end(), [&](CXCursor c) { return text(lib().getCursorSpelling(c)) == name; });
    }

    void type_name(CXCursor c) {
        const std::string name = text(lib().getCursorSpelling(c));
        if (name.empty() || name[0] == '_') return;
        const CXType under = lib().getTypedefDeclUnderlyingType(c);
        const CXType plain = lib().getCanonicalType(under);
        if (plain.kind == CXType_FunctionProto || plain.kind == CXType_FunctionNoProto) return; // only pointers to it are used
        if (plain.kind == CXType_Record && lib().Cursor_isNull(lib().getCursorDefinition(lib().getTypeDeclaration(plain))) != 0) return;
        std::string why;
        const std::optional<std::string> gijk = type(under, why);
        if (!gijk) skip(c, name, why);
        else if (*gijk != gijk_name(name)) alias(gijk_name(name), *gijk);
    }

    void enumeration(CXCursor c) {
        const CXType t = lib().getEnumDeclIntegerType(c);
        std::string why, name = text(lib().getCursorSpelling(c));
        const bool anonymous = name.empty() || name.find(' ') != std::string::npos;
        const std::optional<std::string> gijk = type(t, why);
        if (!gijk) return skip(c, name, why);
        if (!anonymous && name[0] != '_') alias(gijk_name(name), *gijk);
        const bool is_unsigned = lib().getCanonicalType(t).kind == CXType_UInt || lib().getCanonicalType(t).kind == CXType_ULong || lib().getCanonicalType(t).kind == CXType_ULongLong;
        each_child(c, [&](CXCursor item) {
            if (lib().getCursorKind(item) != CXCursor_EnumConstantDecl) return;
            const std::string value = is_unsigned ? std::to_string(lib().getEnumConstantDeclUnsignedValue(item)) : std::to_string(lib().getEnumConstantDeclValue(item));
            constant(text(lib().getCursorSpelling(item)), anonymous && is_unsigned && lib().getEnumConstantDeclValue(item) <= INT32_MAX ? "c_int" : *gijk, value);
        });
    }
    void constant(const std::string& name, const std::string& type, const std::string& value) {
        if (!name.empty() && name[0] != '_' && constants_.insert(name).second) out_.constants.push_back({gijk_name(name), type, value});
    }

    // Lets clang work out what the macros stand for.
    void macros() {
        std::string code = code_;
        std::map<std::string, CXCursor> asked;
        for (const CXCursor c : macros_) {
            const std::string name = text(lib().getCursorSpelling(c));
            if (name.empty() || name[0] == '_' || out_.functions.contains(name)) continue;
            if (lib().Cursor_isMacroFunctionLike(c) != 0) {
                skip(c, name, "it is a macro with parameters");
                continue;
            }
            const std::vector<std::string> words = unit_.tokens(lib().getCursorExtent(c));
            if (words.size() < 2) continue; // it stands for nothing, as in #ifndef X
            const bool simple = std::all_of(words.begin() + 1, words.end(), [](const std::string& w) { return w.find_first_of(";{}#=\\,") == std::string::npos || w[0] == '"'; });
            if (!simple) {
                skip(c, name, "it is a macro that stands for code");
                continue;
            }
            asked[name] = c;
            const bool texts = std::all_of(words.begin() + 1, words.end(), [](const std::string& w) { return w[0] == '"'; });
            code += texts ? "static const char gijk_value_" + name + "[] = " + name + ";\n" : "__auto_type gijk_value_" + name + " = (" + name + ");\n";
        }
        if (asked.empty()) return;
        Unit unit;
        std::map<std::string, CXCursor> found;
        if (unit.parse(code, flags_, CXTranslationUnit_KeepGoing))
            each_child(lib().getTranslationUnitCursor(unit.tu), [&](CXCursor c) {
                const std::string name = text(lib().getCursorSpelling(c));
                if (lib().getCursorKind(c) == CXCursor_VarDecl && name.starts_with("gijk_value_")) found[name.substr(11)] = c;
            });
        for (const auto& [name, macro] : asked) {
            const auto it = found.find(name);
            if (it == found.end() || !evaluate(name, it->second)) skip(macro, name, "it is a macro, but not for a number or a text");
        }
    }

    bool evaluate(const std::string& name, CXCursor variable) {
        const CXType t = lib().getCanonicalType(lib().getCursorType(variable));
        CXCursor what = variable;
        if (t.kind == CXType_ConstantArray)
            each_child(variable, [&](CXCursor c) {
                if (lib().getCursorKind(c) == CXCursor_StringLiteral) what = c;
            });
        const std::unique_ptr<void, void (*)(CXEvalResult)> result(lib().Cursor_Evaluate(what), lib().EvalResult_dispose);
        if (result == nullptr) return false;
        switch (lib().EvalResult_getKind(result.get())) {
        case CXEval_Int: {
            std::string why;
            if (t.kind == CXType_Pointer || t.kind == CXType_Record || t.kind == CXType_Invalid) return false;
            const std::optional<std::string> gijk = type(t, why);
            if (!gijk) return false;
            if (*gijk == "bool") {
                constant(name, *gijk, lib().EvalResult_getAsLongLong(result.get()) != 0 ? "true" : "false");
                return true;
            }
            constant(name, *gijk, lib().EvalResult_isUnsignedInt(result.get()) != 0 ? std::to_string(lib().EvalResult_getAsUnsigned(result.get()))
                                                                                   : std::to_string(lib().EvalResult_getAsLongLong(result.get())));
            return true;
        }
        case CXEval_Float: {
            if (t.kind != CXType_Float && t.kind != CXType_Double) return false;
            const double x = lib().EvalResult_getAsDouble(result.get());
            if (!std::isfinite(x)) return false;
            char digits[64];
            std::snprintf(digits, sizeof digits, "%.17e", x);
            constant(name, t.kind == CXType_Float ? "f32" : "f64", digits);
            return true;
        }
        case CXEval_StrLiteral: {
            const char* const s = lib().EvalResult_getAsStr(result.get());
            if (s == nullptr || !is_utf8(s)) return false;
            std::string code = "\"";
            for (const char* p = s; *p != '\0'; ++p) {
                if (*p == '"' || *p == '\\') (code += '\\') += *p;
                else if (*p == '{' || *p == '}') (code += *p) += *p;
                else if (*p == '\n') code += "\\n";
                else if (*p == '\t') code += "\\t";
                else if (*p == '\r') code += "\\r";
                else if (static_cast<unsigned char>(*p) < 0x20) return false;
                else code += *p;
            }
            constant(name, "str", code + '"');
            return true;
        }
        default: return false;
        }
    }

    Unit unit_;
    CHeader out_;
    std::string code_;
    std::vector<std::string> flags_;
    std::set<std::string> own_files_, told_, aliases_, constants_;
    std::vector<CXCursor> functions_, records_, typedefs_, enums_, macros_;
    std::map<std::string, std::pair<std::optional<std::string>, std::string>> done_; // structs: the name, or why not
};

} // namespace

bool can_read_headers() { return true; }

CHeader read_header(const std::string& name, const std::string& folder, const std::vector<std::string>& folders) {
    return Reader().run(name, folder, folders);
}

} // namespace gijk
