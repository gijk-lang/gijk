#include "sema/exports.hpp"

#include "core/c_names.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <string>
#include <unordered_map>

namespace gijk {
namespace {

// Functions of the C library and of POSIX that a program can hardly be without. A library that defines one of them would
// change what the rest of the program does. Sorted.
constexpr std::array kTaken = std::to_array<std::string_view>({
    "abort", "abs", "accept", "access", "acos", "alarm", "asin", "atan", "atan2", "atexit", "atof", "atoi", "atol", "bind",
    "bsearch", "calloc", "ceil", "chdir", "chmod", "clock", "clone", "close", "connect", "copysign", "cos", "cosh", "ctime",
    "difftime", "div", "dup", "dup2", "execv", "execve", "exit", "exp", "exp2", "fabs", "fclose", "fdopen", "feof", "ferror",
    "fflush", "fgetc", "fgets", "fileno", "floor", "fmax", "fmin", "fmod", "fopen", "fork", "fprintf", "fputc", "fputs",
    "fread", "free", "freopen", "frexp", "fscanf", "fseek", "fstat", "ftell", "fwrite", "getc", "getchar", "getenv", "getpid",
    "gets", "gmtime", "hypot", "index", "ioctl", "isalnum", "isalpha", "isatty", "isdigit", "islower", "isspace", "isupper",
    "kill", "labs", "ldexp", "link", "listen", "llabs", "localtime", "log", "log10", "log1p", "log2", "longjmp", "lseek",
    "malloc", "memchr", "memcmp", "memcpy", "memmove", "memset", "mkdir", "mktime", "mmap", "modf", "munmap", "nanosleep",
    "open", "pause", "perror", "pipe", "poll", "pow", "printf", "putc", "putchar", "puts", "qsort", "raise", "rand", "read",
    "realloc", "recv", "remove", "rename", "rewind", "rindex", "rmdir", "round", "scanf", "select", "send", "setjmp",
    "signal", "sin", "sinh", "sleep", "snprintf", "socket", "sprintf", "sqrt", "srand", "sscanf", "stat", "strcat", "strchr",
    "strcmp", "strcpy", "strdup", "strerror", "strlen", "strncmp", "strncpy", "strrchr", "strstr", "strtod", "strtok",
    "strtol", "sync", "system", "tan", "tanh", "time", "tmpfile", "tolower", "toupper", "trunc", "ungetc", "unlink", "wait",
    "write"});
static_assert(std::is_sorted(kTaken.begin(), kTaken.end()));

struct Problem {
    std::string why, instead;
};

class Exports {
public:
    Exports(Program& program, const Interner& names, DiagnosticEngine& diag) : program_(program), types_(program.types), names_(names), diag_(diag) {}

    void run() {
        std::unordered_map<SymId, Span> seen;
        for (std::uint32_t i = 0; i < program_.functions.size(); ++i) {
            const FnDecl& f = program_.functions[i];
            if (!f.export_c) continue;
            const Ast& tree = program_.modules[f.module].ast;
            const NodeIdx sig = tree.child(f.node, 1);
            const Span at = tree.span(tree.child(sig, 0));
            const std::string word(names_.text(f.name));
            if (!f.pub) {
                const Span fn = tree.span(sig);
                diag_.report(msg("E0331"), at, {word}).fix({fn.file, fn.start, fn.start}, "pub ");
                continue;
            }
            if (!f.type_params.empty()) {
                diag_.report(msg("E0332"), at, {word});
                continue;
            }
            if (word[0] == '_' || is_c_word(word) || std::binary_search(kTaken.begin(), kTaken.end(), word))
                diag_.report(msg("E0333"), at, {word, other_name(word)});
            if (const auto [it, fresh] = seen.emplace(f.name, at); !fresh) diag_.report(msg("E0334"), at, {word}).note(0, it->second);
            signature(f, tree, sig);
        }
    }

private:
    static std::string other_name(std::string word) { // one that C leaves free
        for (char& c : word)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (word.ends_with("_t")) word.resize(word.size() - 2);
        return "my" + std::string(word[0] == '_' ? "" : "_") + word;
    }
    std::string name(TypeId t) const { return type_name(program_, names_, t); }

    void signature(const FnDecl& f, const Ast& tree, NodeIdx sig) {
        const NodeIdx mark = tree.child(f.node, 0);
        const auto report = [&](NodeIdx where, TypeId t, const Problem& p) {
            diag_.report(msg("E0330"), tree.span(where), {name(t), p.why, p.instead}).note(0, tree.span(mark));
        };
        for (const ParamDecl& p : f.params)
            if (parameter_form(program_, p.type) == CForm::None) report(tree.child(p.node, 1), p.type, parameter(p.type));

        const NodeIdx written = tree.child(sig, 3);
        if (written == kNoNode) return;
        const NodeIdx value = tree.kind(written) == NodeKind::ErrorType ? tree.child(written, 0) : written;
        const bool optional = types_.kind(f.result) == TypeKind::Optional;
        const TypeId inner = optional ? types_.arg(f.result) : f.result;
        if (optional && f.error != type::None) {
            report(value, f.result, {"C gets one number that says how it went, and this has two such answers",
                                     "make \"nothing there\" a case of `" + name(f.error) + "`, or leave out the error"});
        } else if (result_form(program_, inner) == CForm::None) {
            report(value, inner, result(inner));
        }
    }

    // The first part of a struct that C does not have.
    Problem inside(TypeId t) {
        const StructDecl& d = program_.structs[types_.data(t)];
        if (d.drop != kNoIndex) return {"it has a `drop` function, and C would never call it", "pass its parts one by one"};
        if (d.fields.empty()) return {"it has no fields, and C has no empty structs", "leave it out"};
        for (const Field& f : d.fields) {
            const TypeId ft = program_.field_type(t, f);
            if (!is_c_plain(program_, ft)) return {"its field `" + std::string(names_.text(f.name)) + "` is `" + name(ft) + "`", "pass its parts one by one, or use a struct with only numbers"};
        }
        return {"C has nothing like it", "pass its parts one by one"};
    }

    Problem parameter(TypeId t) {
        const TypeKind k = types_.kind(t);
        const bool changes = k == TypeKind::Inout;
        const TypeId of = k == TypeKind::View || k == TypeKind::Inout ? types_.arg(t) : t;
        const std::string item = types_.args(of).empty() ? "" : name(types_.arg(of));
        switch (types_.kind(of)) {
        case TypeKind::String:
            if (changes) return {"C cannot make a text of Gijk longer", "return a new `String` instead"};
            return {"it owns memory that C did not get from Gijk", "write `str`: C passes a pointer and a length"};
        case TypeKind::List:
            if (changes) return {"C cannot make a list of Gijk longer", "write `inout [" + item + "]` to change its items, or return a new `List`"};
            return {"it owns memory that C did not get from Gijk", "write `view [" + item + "]`: C passes a pointer and a length"};
        case TypeKind::Slice: return {"C has nothing like the items, `" + item + "`", "use items that are numbers, or structs with only numbers"};
        case TypeKind::Array:
            if (of == t) return {"C cannot pass an array by value", "write `view " + name(t) + "`"};
            return {"C has nothing like the items, `" + item + "`", "use items that are numbers, or structs with only numbers"};
        case TypeKind::Optional: return {"C cannot leave out a value", "take a `bool` and the value, or write two functions"};
        case TypeKind::Struct: return inside(of);
        case TypeKind::Enum: return {"its cases have values, and C cannot check which ones are there", "pass a number that says which case it is, and the values"};
        case TypeKind::Handle: return {"C gets a copy of a handle and cannot change the one in Gijk", "take `" + name(of) + "`, and return the new one"};
        case TypeKind::Tuple: return {"C has no tuples", "take the values one by one, or make a struct"};
        case TypeKind::Str: return {"C cannot change which text it is", "take `str`, and return the new one"};
        default: return {"only Gijk knows how to use it", "keep it inside Gijk, and pass numbers, texts or `view [T]`"};
        }
    }

    Problem result(TypeId t) {
        const TypeKind k = types_.kind(t);
        switch (k) {
        case TypeKind::View: case TypeKind::Inout:
            if (k == TypeKind::Inout || types_.kind(types_.arg(t)) != TypeKind::Slice) return {"C cannot see when it may no longer look at it", "return a copy"};
            return {"C has nothing like the items", "use items that are numbers, or structs with only numbers"};
        case TypeKind::List: return {"C has nothing like the items, `" + name(types_.arg(t)) + "`", "use items that are numbers, or structs with only numbers"};
        case TypeKind::Array: return {"a C function cannot return an array", "take `inout " + name(t) + "` and fill it, or return a struct"};
        case TypeKind::Struct: return inside(t);
        case TypeKind::Enum: return {"its cases have values", "return a struct with a number that says which case it is, and the values"};
        case TypeKind::Tuple: return {"C has no tuples", "return a struct"};
        case TypeKind::Optional: return {"C gets one answer to \"is it there?\", and this has two", "leave out one `?`"};
        default: return {"only Gijk knows how to use it", "keep it inside Gijk, and return numbers, a `String` or a `List`"};
        }
    }

    Program& program_;
    TypeTable& types_;
    const Interner& names_;
    DiagnosticEngine& diag_;
};

} // namespace

bool is_c_plain(Program& program, TypeId t) {
    if (t == type::Bool || is_number(t) || t == type::Raw || t == type::CStr || program.is_plain_enum(t)) return true;
    if (program.types.kind(t) != TypeKind::Struct) return false;
    const StructDecl& d = program.structs[program.types.data(t)];
    if (d.drop != kNoIndex || d.fields.empty()) return false;
    for (const Field& f : d.fields) {
        TypeId ft = program.field_type(t, f);
        while (program.types.kind(ft) == TypeKind::Array && program.types.data(ft) > 0) ft = program.types.arg(ft);
        if (!is_c_plain(program, ft)) return false;
    }
    return true;
}

CForm parameter_form(Program& program, TypeId t) {
    const TypeTable& types = program.types;
    if (is_c_plain(program, t)) return CForm::Plain;
    if (t == type::Str) return CForm::Text;
    const TypeKind k = types.kind(t);
    if (k == TypeKind::Handle) return CForm::Handle;
    if (k != TypeKind::View && k != TypeKind::Inout) return CForm::None;
    const TypeId of = types.arg(t);
    if (types.kind(of) == TypeKind::Slice) return is_c_plain(program, types.arg(of)) ? CForm::Slice : CForm::None;
    if (types.kind(of) == TypeKind::Array) return types.data(of) > 0 && is_c_plain(program, types.arg(of)) ? CForm::Pointer : CForm::None;
    return is_c_plain(program, of) ? CForm::Pointer : CForm::None;
}

CForm result_form(Program& program, TypeId t) {
    const TypeTable& types = program.types;
    if (t == type::Void) return CForm::Void;
    if (is_c_plain(program, t)) return CForm::Plain;
    if (t == type::Str) return CForm::Text;
    if (t == type::String) return CForm::OwnedText;
    const TypeKind k = types.kind(t);
    if (k == TypeKind::Handle) return CForm::Handle;
    if (k == TypeKind::List && is_c_plain(program, types.arg(t))) return CForm::OwnedList;
    if (k == TypeKind::View && types.kind(types.arg(t)) == TypeKind::Slice && is_c_plain(program, types.arg(types.arg(t)))) return CForm::Slice;
    return CForm::None;
}

std::vector<std::uint32_t> looked_at(const Program& program, const FnDecl& f) {
    std::vector<std::uint32_t> out;
    if (!program.borrows(f.result)) return out;
    if (!f.from.empty()) return f.from;
    for (std::uint32_t i = 0; i < f.params.size(); ++i)
        if (program.borrows(f.params[i].type)) out.push_back(i);
    return out.size() == 1 ? out : std::vector<std::uint32_t>{};
}

void check_exports(Program& program, const Interner& names, DiagnosticEngine& diag) { Exports(program, names, diag).run(); }

} // namespace gijk
