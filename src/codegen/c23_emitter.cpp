#include "codegen/c23_emitter.hpp"

#include "codegen/c_boundary.hpp"
#include "codegen/c_types.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

namespace gijk {
namespace {

using namespace c;
using hir::BlockIdx;
using hir::DropKind;
using hir::Expr;
using hir::ExprIdx;
using hir::Function;
using hir::kNone;
using hir::LocalVar;
using hir::Op;
using hir::Stmt;
using hir::StmtIdx;
using hir::StmtKind;

class Emitter final : public Types {
public:
    Emitter(Program& program, const SourceManager& sources, const Interner& names, const std::vector<Function>& functions,
            const std::vector<std::uint32_t>* tests = nullptr)
        : Types(program, sources, names), all_(functions), tests_(tests) {
        for (const CImport& h : program.headers) reserve(h.info.names, h.info.macros);
    }

    std::string run() {
        // The first round finds every name of the file, so that in the second one no variable hides a function.
        round();
        forget();
        return round();
    }

    Library run_library(std::string_view name) {
        for (const FnDecl& f : program_.functions) // their names must stay as they are
            if (f.export_c) global("export " + std::string(names_.text(f.name)), std::string(names_.text(f.name)));
        library_round(name);
        forget();
        return library_round(name);
    }

private:
    struct Instance {
        std::uint32_t function;
        std::vector<TypeId> with;
        std::string name;
    };

    void forget() {
        restart();
        queue_.clear();
        known_.clear();
        calls_.clear();
        code_.clear();
        prototypes_.clear();
        from_c_.clear();
    }
    void functions() {
        for (std::size_t i = 0; i < queue_.size(); ++i) { // the queue grows while it runs
            const Instance next = queue_[i];
            now_ = next.name;
            function(next);
        }
    }
    std::string made_by() const {
        return "// Made by gijk from " + std::string(sources_.file(program_.modules[0].file).name()) + ". Changes here are lost when it is built again.\n";
    }

    std::string round() {
        now_.clear();
        const std::string start = main_function();
        functions();
        const std::string types = definitions();
        return made_by() + includes() + '\n' + types + '\n' + prototypes_ + helper_prototypes() + '\n' + helpers() + from_c_ + code_ + recursive_functions() + start;
    }

    Library library_round(std::string_view name) {
        now_.clear();
        std::string word(name);
        for (char& ch : word)
            if (std::isalnum(static_cast<unsigned char>(ch)) == 0) ch = '_';
        if (word.empty() || std::isdigit(static_cast<unsigned char>(word[0])) != 0 || word[0] == '_') word.insert(0, "lib");
        const std::string give_back = global("give back", word + "_free");
        std::string prototypes, code;
        bool gives_memory = false;
        for (std::uint32_t i = 0; i < program_.functions.size(); ++i) {
            const FnDecl f = program_.functions[i];
            if (!f.export_c) continue;
            const CFunction out = export_function(*this, program_, sources_, names_, f, instance(i, {}), give_back);
            prototypes += out.prototype;
            code += out.code;
            gives_memory = gives_memory || out.gives_memory;
        }
        functions();
        const std::string types = definitions();

        std::string guard = word;
        for (char& ch : guard) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        guard = "GIJK_LIBRARY_" + guard + "_H";
        Library out;
        out.header = made_by() + kRules + "#ifndef " + guard + "\n#define " + guard + "\n\n" + kHeaderStart + header_types() + prototypes;
        if (gives_memory) out.header += "// Frees a result that belongs to you. Null is fine. Never use `free` for it.\nvoid " + give_back + "(void *result);\n\n";
        out.header += kHeaderEnd;
        const std::string file = std::string(name);
        out.code = made_by() + includes() + "#include " + quoted(file + ".h") + "\n\n" + types + '\n' + prototypes_ + helper_prototypes() + '\n' + helpers() + from_c_ + code_ +
                   "// ---- What C can call ----\n\n" + code;
        if (gives_memory) out.code += "GIJK_EXPORT void " + give_back + "(void *result) { gijk_take_back(result); }\n";
        out.code += "[[gnu::weak]] GIJK_EXPORT void gijk_set_trap_hook(GijkTrapHook hook) { gijk_trap_hook = hook; }\n";
        return out;
    }

    static constexpr const char* kRules =
        "//\n"
        "// What every function here asks for. It checks this first, and stops the program with a message when it is not so.\n"
        "// - No pointer is null, except one for 0 items.\n"
        "// - Text is UTF-8. It comes with its length in bytes, and needs no zero byte at its end.\n"
        "// - The memory of a pointer without `const`, which the function changes, is not also the memory of another argument.\n"
        "//   This is not checked for `result` and `result_len`.\n"
        "// The functions use your memory only until they return, and never free it.\n";
    static constexpr const char* kHeaderStart =
        "#include <stdbool.h>\n"
        "#include <stddef.h>\n"
        "#include <stdint.h>\n"
        "\n"
        "#ifdef __cplusplus\n"
        "extern \"C\" {\n"
        "#endif\n"
        "\n";
    static constexpr const char* kHeaderEnd =
        "// Every library that gijk makes has these lines.\n"
        "#ifndef GIJK_TRAP_HOOK\n"
        "#define GIJK_TRAP_HOOK\n"
        "typedef struct GijkTrap {\n"
        "    const char *message;\n"
        "    const char *file; // null when the place is not known\n"
        "    uint32_t line;\n"
        "} GijkTrap;\n"
        "typedef void (*GijkTrapHook)(const GijkTrap *trap);\n"
        "#endif\n"
        "\n"
        "// Gijk code stops the program instead of doing something undefined, for example when an index is too large. The hook\n"
        "// runs first, in place of the message on stderr. The program then ends with exit code 101. The hook must not leave with\n"
        "// longjmp or an exception. Set it before other threads use the library. Null brings the message back.\n"
        "void gijk_set_trap_hook(GijkTrapHook hook);\n"
        "\n"
        "#ifdef __cplusplus\n"
        "}\n"
        "#endif\n"
        "\n"
        "#endif\n";

    std::string includes() const {
        std::string out;
        if (!program_.headers.empty()) out += "// C code may change Gijk values through other types: compile this with -fno-strict-aliasing.\n";
        out += "#include \"gijk_rt.h\"\n";
        for (const CImport& h : program_.headers) out += "#include " + quoted(h.name) + '\n';
        // The runtime and the helpers of every type use these names, also inside macros that come after the header.
        static constexpr const char* kOurs[] = {
            "a",      "as",    "at",     "b",        "bytes",  "capacity", "cold",         "count",  "data",       "e",     "entries", "error",
            "file",   "first", "from",   "generation", "gnu",  "h",        "has",          "hash",   "heap",       "hole",  "i",       "index",
            "item",   "items", "j",      "key",      "l",      "last",     "len",          "line",   "look",       "looked", "m",      "mask",
            "maybe_unused", "n", "needed", "next",   "noinline", "ok",     "out",          "p",      "r",          "region", "result", "s",
            "self",   "size",  "slot_count", "slots", "small", "tag",      "taken",        "text",   "to",         "used",  "value",   "weak"};
        for (const char* word : kOurs)
            if (std::any_of(program_.headers.begin(), program_.headers.end(), [&](const CImport& h) { return h.info.macros.contains(word); }))
                out += std::string("#undef ") + word + '\n';
        return out;
    }

    // ---- Functions ----

    // A C function behind one with the types of Gijk. A c_str can also be given as a text, one bit in `texts` for each parameter.
    std::string c_function(std::uint32_t index, std::uint64_t texts) {
        const FnDecl f = program_.functions[index];
        const std::string c(names_.text(f.name));
        const std::string name = global("c " + std::to_string(index) + ' ' + std::to_string(texts), "c_" + c);
        if (!known_.insert(name).second) return name;
        std::string params, args, before, after;
        for (std::size_t i = 0; i < f.params.size(); ++i) {
            const TypeId t = f.params[i].type;
            const std::string n = std::to_string(i + 1), x = "x" + n;
            const bool text = (texts >> i & 1) != 0;
            params += (i == 0 ? "" : ", ") + declare(text ? "GijkStr" : type(t), x);
            args += i == 0 ? "" : ", ";
            if (text) {
                before += "    char small" + n + "[256];\n    char *t" + n + " = gijk_text_for_c(" + x + ", small" + n + ", sizeof small" + n + ", " + quoted(c) + ", file, line);\n";
                after += "    if (t" + n + " != small" + n + ") gijk_heap.release(t" + n + ", " + x + ".len + 1, 1);\n";
                args += 't' + n;
            } else if (types_.kind(t) == TypeKind::Struct) {
                before += "    " + program_.structs[types_.data(t)].c_type + " s" + n + ";\n    __builtin_memcpy(&s" + n + ", &" + x + ", sizeof s" + n + ");\n";
                args += 's' + n;
            } else {
                args += x;
            }
        }
        const std::string result = type(f.result);
        std::string call = '(' + c + ")(" + args + ')';
        std::string end;
        if (types_.kind(f.result) == TypeKind::Struct) {
            call = program_.structs[types_.data(f.result)].c_type + " s = " + call;
            end = "    " + result + " out;\n    __builtin_memcpy(&out, &s, sizeof out);\n    return out;\n";
        } else if (f.result != type::Void) {
            call = result + " out = (" + result + ')' + call;
            end = "    return out;\n";
        }
        if (texts != 0) params += ", const char *file, uint32_t line";
        from_c_ += "GIJK_FN " + declare(result, name) + '(' + (params.empty() ? "void" : params) + ") {\n" + before + "    " + call + ";\n" + after + end + "}\n\n";
        return name;
    }

    std::string instance(std::uint32_t index, const std::vector<TypeId>& with) {
        std::string key = "fn " + std::to_string(index);
        for (const TypeId t : with) key += ' ' + std::to_string(t);
        const FnDecl& f = program_.functions[index];
        std::string wish = program_.modules[f.module].name;
        std::size_t first = 0;
        if (f.owner != kNoIndex) {
            const StructDecl& s = program_.structs[f.owner];
            first = s.params.size();
            wish = name_of(types_.make(TypeKind::Struct, f.owner, std::span(with).first(first)));
        }
        for (char& ch : wish)
            if (std::isalnum(static_cast<unsigned char>(ch)) == 0) ch = '_';
        if (wish.empty() || std::isdigit(static_cast<unsigned char>(wish[0])) != 0) wish.insert(0, "m");
        wish += '_' + std::string(names_.text(f.name));
        for (std::size_t i = first; i < with.size(); ++i) wish += '_' + name_of(with[i]);
        const std::string name = global(key, wish.substr(0, 150));
        if (!now_.empty()) calls_[now_].insert(name);
        if (known_.insert(name).second) queue_.push_back({index, with, name});
        return name;
    }
    std::string user_drop(TypeId owner) override {
        const std::vector<TypeId> with(types_.args(owner).begin(), types_.args(owner).end());
        return instance(program_.structs[types_.data(owner)].drop, with);
    }

    TypeId result_of(const FnDecl& f) {
        const TypeId good = fill(f.result);
        return f.error == type::None ? good : types_.make(TypeKind::Result, {good, fill(f.error)});
    }

    void function(const Instance& it) {
        f_ = &all_[it.function];
        decl_ = &program_.functions[it.function];
        with_ = it.with;
        module_ = &program_.modules[decl_->module];
        used_names_.clear();
        locals_.clear();
        flags_.clear();
        labels_.clear();
        for (const LocalVar& l : f_->locals) {
            locals_.push_back(local_name(l.name));
            flags_.push_back(l.flag ? local_name(l.name + "_live") : "");
        }
        find_homes();

        const Span span = module_->ast.span(decl_->node);
        next_comment_ = 0;
        const std::vector<Comment>& comments = module_->tokens.comments;
        while (next_comment_ < comments.size() && comments[next_comment_].start < span.start) ++next_comment_;

        std::string params;
        for (std::size_t i = 0; i < decl_->params.size(); ++i) {
            const TypeId t = fill(decl_->params[i].type);
            // Rule 3: nothing else in the call can reach what an `inout` parameter points at. Only a region may be lent twice.
            const bool alone = types_.kind(t) == TypeKind::Inout && is_pointer(t) && types_.arg(t) != type::Region;
            params += (i == 0 ? "" : ", ") + declare(type(t), (alone ? "restrict " : "") + locals_[i]);
        }
        const TypeId result = result_of(*decl_);
        const std::string signature = "static " + declare(type(result), it.name) + '(' + (params.empty() ? "void" : params) + ')';
        prototypes_ += signature + ";\n";

        out_.clear();
        depth_ = 1;
        line_ = line_of(span);
        for (std::size_t i = 0; i < f_->locals.size(); ++i) {
            const LocalVar& l = f_->locals[i];
            if (l.is_param) {
                if (l.flag) put("bool " + flags_[i] + " = true;");
            } else if (lifted_[i]) {
                put(declare(type(fill(l.type)), locals_[i]) + ';');
                if (l.flag) put("bool " + flags_[i] + " = false;");
            }
        }
        block(f_->body);
        write_comments(span.end);
        if (result != type::Void && !leaves(f_->body)) put("gijk_unreachable(GIJK_HERE);");
        code_ += comments_above(decl_->module, span.start, 0) + "#line " + std::to_string(line_of(span)) + ' ' +
                 quoted(sources_.file(span.file).name()) + '\n' + signature + " {\n" + out_ + "}\n\n";
    }

    std::string local_name(const std::string& wish) {
        const std::string base = safe_name(wish);
        std::string name = base;
        for (int i = 2; is_global(name) || !used_names_.insert(name).second; ++i) name = base + '_' + std::to_string(i);
        return name;
    }

    // A variable that is used outside of the block that gives it a value is declared at the start of the function.
    void find_homes() {
        homes_.assign(f_->locals.size(), 0);
        lifted_.assign(f_->locals.size(), false);
        std::vector<BlockIdx> open;
        look_through(f_->body, open);
    }
    void look_through(BlockIdx b, std::vector<BlockIdx>& open) {
        if (b == kNone) return;
        open.push_back(b);
        const auto home = [&](std::uint32_t l) {
            if (homes_[l] != 0) lifted_[l] = true; // it gets a value in two places
            homes_[l] = b;
        };
        const auto use = [&](std::uint32_t l) {
            if (!f_->locals[l].is_param && std::find(open.begin(), open.end(), homes_[l]) == open.end()) lifted_[l] = true;
        };
        for (const StmtIdx i : f_->blocks[b]) {
            const Stmt& s = f_->stmts[i];
            each_local(s.a, use);
            each_local(s.b, use);
            if (s.kind == StmtKind::Declare || s.kind == StmtKind::Init) home(s.local);
            if (s.kind == StmtKind::Drop && s.drop != DropKind::Never) use(s.local);
            if (s.kind == StmtKind::Count) homes_[s.local] = s.then;
            look_through(s.then, open);
            look_through(s.other, open);
        }
        open.pop_back();
    }
    template <class F> void each_local(ExprIdx i, F&& f) const {
        if (i == kNone) return;
        const Expr& e = f_->exprs[i];
        if (e.op == Op::Local || e.op == Op::NextPiece) f(e.index);
        if (e.op != Op::Local) {
            each_local(e.a, f);
            if (e.op != Op::CasePart) each_local(e.b, f);
            each_local(e.c, f);
        }
        for (const ExprIdx a : f_->args_of(e)) each_local(a, f);
    }

    // ---- Lines ----

    TypeId fill(TypeId t) { return types_.substitute(t, decl_->type_params, with_); }
    TypeId type_of(ExprIdx e) { return fill(f_->exprs[e].type); }
    std::uint32_t line_of(Span s) const { return sources_.file(s.file).line_of(s.start); }

    void put(const std::string& text) { // a statement
        out_ += "#line " + std::to_string(line_) + '\n';
        close(text);
    }
    void close(const std::string& text) { out_ += std::string(static_cast<std::size_t>(depth_) * 4, ' ') + text + '\n'; }
    void at(Span s) { // the next statements belong to this place
        line_ = line_of(s);
        write_comments(s.start);
    }
    void write_comments(std::uint32_t before) {
        const std::vector<Comment>& all = module_->tokens.comments;
        const SourceFile& file = sources_.file(module_->file);
        while (next_comment_ < all.size()) {
            const Comment& c = all[next_comment_];
            if (c.start >= before && (c.own_line || file.line_of(c.start) != file.line_of(before))) return;
            if (c.start >= module_->ast.span(decl_->node).end) return;
            out_ += comment(*module_, c, depth_);
            ++next_comment_;
        }
    }
    // The file and line for a check. A statement can go over several lines.
    std::string here(Span s) const {
        const std::uint32_t line = line_of(s);
        return line == line_ ? "GIJK_HERE" : "__FILE__, " + std::to_string(line);
    }

    // ---- Statements ----

    void block(BlockIdx b) {
        for (const StmtIdx s : f_->blocks[b]) statement(f_->stmts[s]);
    }
    void inner_block(BlockIdx b) {
        ++depth_;
        block(b);
        --depth_;
    }

    TypeId dropped_type(const Stmt& s) {
        const TypeId t = fill(f_->locals[s.local].type);
        return f_->locals[s.local].is_inout ? types_.arg(t) : t;
    }
    bool drops(const Stmt& s) { return s.kind == StmtKind::Drop && s.drop != DropKind::Never && needs_drop(dropped_type(s)); }
    bool empty(BlockIdx b) {
        for (const StmtIdx i : f_->blocks[b]) {
            const Stmt& s = f_->stmts[i];
            if (s.kind == StmtKind::Drop ? drops(s) : s.kind == StmtKind::Scope ? s.label != 0 || !empty(s.then) : s.kind != StmtKind::None) return false;
        }
        return true;
    }

    // Can C see that the code after a block is not reached?
    bool leaves(BlockIdx b) {
        for (std::size_t i = f_->blocks[b].size(); i-- > 0;) {
            const Stmt& s = f_->stmts[f_->blocks[b][i]];
            if (s.kind == StmtKind::Drop && !drops(s)) continue;
            if (s.kind == StmtKind::Scope && s.label == 0) return leaves(s.then);
            if (s.kind == StmtKind::If) return s.other != kNone && leaves(s.then) && leaves(s.other);
            return s.kind == StmtKind::Return || s.kind == StmtKind::Never;
        }
        return false;
    }

    // The variable that a place is a part of.
    std::uint32_t root_of(ExprIdx i) const {
        for (;;) {
            const Expr& e = f_->exprs[i];
            switch (e.op) {
            case Op::Local: return e.index;
            case Op::Field: case Op::Part: case Op::CasePart: case Op::SomeValue: case Op::OkValue: case Op::ErrValue: i = e.a; break;
            default: return kNoIndex;
            }
        }
    }
    // Variables with a flag that lose their value in an expression.
    std::string moved_flags(ExprIdx i) {
        if (i == kNone) return "";
        const Expr& e = f_->exprs[i];
        std::string out;
        if (e.op == Op::Move) {
            const std::uint32_t root = root_of(e.a);
            if (root != kNoIndex && f_->locals[root].flag && f_->exprs[e.a].op != Op::Field) out = flags_[root] + " = false;\n";
        }
        if (e.op == Op::Local) return out;
        out += moved_flags(e.a);
        if (e.op != Op::CasePart) out += moved_flags(e.b);
        out += moved_flags(e.c);
        for (const ExprIdx a : f_->args_of(e)) out += moved_flags(a);
        return out;
    }
    void before(ExprIdx i) {
        const std::string all = moved_flags(i);
        for (std::size_t from = 0; from < all.size();) {
            const std::size_t end = all.find('\n', from);
            put(all.substr(from, end - from));
            from = end + 1;
        }
    }

    void drop_place(TypeId t, const std::string& place, DropKind kind, std::uint32_t local) {
        if (kind == DropKind::Never || kind == DropKind::Unknown || !needs_drop(t)) return;
        put((kind == DropKind::IfLive ? "if (" + flags_[local] + ") " : "") + drop(t, place));
    }

    void statement(const Stmt& s) {
        switch (s.kind) {
        case StmtKind::None: return;
        case StmtKind::Declare:
            if (lifted_[s.local]) {
                if (!f_->locals[s.local].flag) return;
                at(s.span);
                return put(flags_[s.local] + " = false;");
            }
            at(s.span);
            put(declare(type(fill(f_->locals[s.local].type)), locals_[s.local]) + ';');
            if (f_->locals[s.local].flag) put("bool " + flags_[s.local] + " = false;");
            return;
        case StmtKind::Init: {
            const LocalVar& l = f_->locals[s.local];
            at(s.span);
            before(s.a);
            const std::string v = value(s.a, true);
            put((lifted_[s.local] ? locals_[s.local] : declare(type(fill(l.type)), locals_[s.local])) + " = " + v + ';');
            if (l.flag) put((lifted_[s.local] ? "" : "bool ") + flags_[s.local] + " = true;");
            return;
        }
        case StmtKind::Assign: return assign(s);
        case StmtKind::Eval: {
            const Expr& e = f_->exprs[s.a];
            if (e.op == Op::Unit) return;
            at(s.span);
            before(s.a);
            if (e.op == Op::Show) return put(show_statement(e));
            const std::string v = value(s.a, true);
            if (v.empty()) return;
            return put((type_of(s.a) == type::Void || type_of(s.a) == type::Never ? "" : "(void)") + (type_of(s.a) == type::Void ? v : '(' + v + ')') + ';');
        }
        case StmtKind::If: return branch(s);
        case StmtKind::Loop:
            at(s.span);
            put("while (true) {"); // C may think that every other loop ends some time
            inner_block(s.then);
            return close("}");
        case StmtKind::Count: {
            at(s.span);
            before(s.a);
            before(s.b);
            const std::string i = locals_[s.local], end = local_name(f_->locals[s.local].name + "_end");
            const std::string from = value(s.a, true), to = value(s.b, true);
            put("for (" + type(fill(f_->locals[s.local].type)) + ' ' + i + " = " + from + ", " + end + " = " + to + "; " + i + " < " + end + "; ++" + i + ") {");
            inner_block(s.then);
            return close("}");
        }
        case StmtKind::Break: at(s.span); return put("break;");
        case StmtKind::Continue: at(s.span); return put("continue;");
        case StmtKind::Return: return leave(s);
        case StmtKind::Drop:
            if (!drops(s)) return;
            at(s.span);
            drop_place(dropped_type(s), f_->locals[s.local].is_inout ? follow(locals_[s.local]) : locals_[s.local], s.drop, s.local);
            if (f_->locals[s.local].flag) put(flags_[s.local] + " = false;"); // it may end before its block does
            return;
        case StmtKind::Scope:
            // Names are different in the whole function, so a block needs no braces.
            block(s.then);
            if (s.label != 0) put(label(s.label) + ":;");
            return;
        case StmtKind::Leave: return put("goto " + label(s.label) + ';');
        case StmtKind::Never: at(s.span); return put("gijk_unreachable(GIJK_HERE);");
        }
    }
    std::string label(std::uint32_t l) {
        std::string& name = labels_[l];
        if (name.empty()) name = local_name("match_end");
        return name;
    }

    void assign(const Stmt& s) {
        at(s.span);
        before(s.b);
        const TypeId t = type_of(s.a);
        const std::uint32_t caller = f_->caller_variable(s.a), root = caller != kNoIndex ? caller : root_of(s.a);
        const std::string v = value(s.b, true), to = place(s.a);
        if (s.drop == DropKind::Never || s.drop == DropKind::Unknown || !needs_drop(t)) {
            put(to + " = " + v + ';');
        } else { // the new value may be made from the old one
            const std::string fresh = local_name("fresh");
            put(declare(type(t), fresh) + " = " + v + ';');
            drop_place(t, to, s.drop, root);
            put(to + " = " + fresh + ';');
        }
        if (root == kNoIndex) return;
        const LocalVar& l = f_->locals[root];
        if (l.flag && (f_->exprs[s.a].op == Op::Local || l.hidden || caller != kNoIndex)) put(flags_[root] + " = true;");
    }

    void branch(const Stmt& s) {
        at(s.span);
        before(s.a);
        std::string word = "if (";
        const Stmt* now = &s;
        for (;;) {
            put(word + value(now->a, true) + ") {");
            inner_block(now->then);
            if (now->other == kNone || empty(now->other)) break;
            // A chain of else and if stays flat.
            const std::vector<StmtIdx>& other = f_->blocks[now->other];
            const Stmt* only = other.size() == 1 ? &f_->stmts[other[0]] : nullptr;
            if (only == nullptr || only->kind != StmtKind::If || !moved_flags(only->a).empty()) {
                close("} else {");
                inner_block(now->other);
                break;
            }
            close("}");
            at(only->span);
            word = "else if (";
            now = only;
        }
        close("}");
    }

    // A value that no drop can change.
    bool steady(ExprIdx i) {
        const Expr& e = f_->exprs[i];
        switch (e.op) {
        case Op::Unit: case Op::Int: case Op::Float: case Op::Bool: case Op::Text: case Op::Empty: return true;
        case Op::Move: case Op::Copy: return f_->exprs[e.a].op == Op::Local;
        case Op::Some: case Op::Ok: case Op::Err: return steady(e.a);
        case Op::Struct: case Op::Case: case Op::Tuple:
            for (const ExprIdx a : f_->args_of(e))
                if (!steady(a)) return false;
            return true;
        default: return false;
        }
    }
    void leave(const Stmt& s) {
        at(s.span);
        if (s.a == kNone) {
            block(s.then);
            return put("return;");
        }
        before(s.a);
        if (empty(s.then) || steady(s.a)) {
            block(s.then);
            return put("return " + value(s.a, true) + ';');
        }
        const std::string result = local_name("result");
        put(declare(type(type_of(s.a)), result) + " = " + value(s.a, true) + ';');
        block(s.then);
        put("return " + result + ';');
    }

    // ---- Places ----

    std::string place(ExprIdx i) {
        const Expr e = f_->exprs[i];
        switch (e.op) {
        case Op::Local: return locals_[e.index];
        case Op::Field: {
            const StructDecl& d = program_.structs[types_.data(type_of(e.a))];
            return member(place(e.a), field_name(d.fields[e.index].name));
        }
        case Op::Part: return member(place(e.a), '_' + std::to_string(e.index));
        case Op::CasePart: {
            const EnumCase& c = program_.enums[types_.data(type_of(e.a))].cases[e.index];
            return member(place(e.a), "as." + field_name(c.name) + '.' + field_name(c.fields[e.b].name));
        }
        case Op::SomeValue: case Op::OkValue: return member(place(e.a), "value");
        case Op::ErrValue: return member(place(e.a), "error");
        case Op::Deref: {
            const TypeId have = type_of(e.a);
            const std::string v = value(e.a);
            return have != fill(e.type) && is_pointer(have) ? follow(v) : v;
        }
        case Op::Index: {
            const TypeId owner = type_of(e.a);
            const std::string o = place(e.a);
            if (e.index == 1) return member(o, "items") + '[' + value(e.b, true) + ']';
            const std::string index = ", " + value(e.b, true) + ", " + here(e.span) + ')';
            if (types_.kind(owner) == TypeKind::List) return '*' + type(owner) + "_at(" + address(o) + index;
            const std::string slice = slice_of(owner, o);
            return '*' + type(types_.make(TypeKind::Slice, {types_.arg(owner)})) + "_at(" + slice + index;
        }
        case Op::MapKey: return member(place(e.a), "entries[" + value(e.b, true) + "].key");
        case Op::MapValue: return member(place(e.a), "entries[" + value(e.b, true) + "].value");
        default: return value(i);
        }
    }

    // All items of a list, an array or a slice.
    std::string slice_of(TypeId t, const std::string& where) {
        if (types_.kind(t) == TypeKind::Slice) return where;
        return helper(t, "slice") + '(' + address(where) + ')';
    }
    // The same for a value that is a view or inout.
    std::string slice_of_ref(ExprIdx i) {
        const TypeId t = type_of(i);
        const std::string v = value(i);
        return is_pointer(t) ? slice_of(types_.arg(t), follow(v)) : v;
    }

    // ---- Values ----

    // `bare`: nothing else stands next to it, so it needs no parentheses.
    std::string value(ExprIdx i, bool bare = false) {
        const Expr e = f_->exprs[i];
        const TypeId t = fill(e.type);
        const auto wrap = [&](const std::string& s) { return bare ? s : '(' + s + ')'; };
        switch (e.op) {
        case Op::None: case Op::Unit: return "";
        case Op::Int: return whole_number(e, t);
        case Op::Float: return real_number(std::bit_cast<double>(e.number), t);
        case Op::Bool: return e.index == 1 ? "true" : "false";
        case Op::Text: return (t == type::String ? "GIJK_STRING(" : "GIJK_STR(") + quoted(f_->texts[e.index]) + ')';
        case Op::Empty: return '(' + type(t) + "){}";

        case Op::Copy: case Op::Move: return place(e.a);
        case Op::View: case Op::Inout: return is_pointer(t) && type_of(e.a) != t ? address(place(e.a)) : place(e.a);
        case Op::AsStr: return "gijk_as_str(" + address(place(e.a)) + ')';
        case Op::AsSlice: return slice_of(type_of(e.a), place(e.a));

        case Op::Struct: case Op::Case: case Op::Tuple: case Op::Array: case Op::List: return new_value(e, t);
        case Op::Some: return '(' + type(t) + "){true, " + value(e.a, true) + '}';
        case Op::Ok: return '(' + type(t) + (types_.arg(t, 0) == type::Void ? "){.ok = true}" : "){.ok = true, .value = " + value(e.a, true) + '}');
        case Op::Err: return '(' + type(t) + "){.ok = false, .error = " + value(e.a, true) + '}';

        case Op::Neg: return is_float(t) ? "(-" + value(e.a) + ')' : "gijk_" + name_of(t) + "_neg(" + value(e.a, true) + ", " + here(e.span) + ')';
        case Op::BitNot: return '(' + type(t) + ")~" + value(e.a);
        case Op::Not: return '!' + value(e.a);
        case Op::Binary: return binary(e, t, bare);
        case Op::TextCompare: {
            const std::string both = value(e.a, true) + ", " + value(e.b, true) + ')';
            if (e.tok == Tok::EqualEqual) return "gijk_str_equal(" + both;
            if (e.tok == Tok::BangEqual) return "!gijk_str_equal(" + both;
            return wrap("gijk_str_compare(" + both + ' ' + std::string(operator_text(e.tok)) + " 0");
        }
        case Op::Convert: return convert(e, t);
        case Op::And: return wrap(value(e.a) + " && " + value(e.b));
        case Op::Or: return wrap(value(e.a) + " || " + value(e.b));
        case Op::OrElse: {
            const std::string from = place(e.a);
            return wrap(member(from, "has") + " ? " + member(from, "value") + " : " + value(e.b));
        }

        case Op::IsSome: return member(place(e.a), "has");
        case Op::IsOk: return member(place(e.a), "ok");
        case Op::IsCase: return wrap(tag(type_of(e.a), place(e.a)) + " == " + case_name(type_of(e.a), e.index));

        case Op::Cut: {
            const std::string f = t == type::Str ? "gijk_str" : type(t), v = value(e.a, true);
            if (e.b == kNone && e.c == kNone) return v;
            const std::string from = e.b == kNone ? "0" : value(e.b, true);
            return f + (e.c == kNone ? "_cut_rest(" : "_cut(") + v + ", " + from + ", " + (e.c == kNone ? "" : value(e.c, true) + ", ") + here(e.span) + ')';
        }
        case Op::SliceLen: return member(value(e.a), "len");
        case Op::Call: return call(e);
        case Op::Builtin: return builtin(e, t);
        case Op::Show: return "";
        case Op::NextPiece: return "gijk_next_piece(" + address(place(e.a)) + ", &" + locals_[e.index] + ')';
        default: return place(i);
        }
    }

    static std::string whole_number(const Expr& e, TypeId t) {
        constexpr std::uint64_t most = std::uint64_t{1} << 63;
        if (e.index == 1) return e.number == most ? "INT64_MIN" : '-' + std::to_string(e.number);
        return std::to_string(e.number) + (!is_signed(t) && e.number >= most ? "u" : "");
    }
    static std::string real_number(double d, TypeId t) {
        std::array<char, 40> text{};
        for (int digits = 6; digits <= 17; ++digits) {
            std::snprintf(text.data(), text.size(), "%.*g", digits, d);
            if (std::strtod(text.data(), nullptr) == d) break;
        }
        std::string out = text.data();
        if (out.find_first_of(".en") == std::string::npos) out += ".0";
        if (std::isinf(d)) out = d < 0 ? "-INFINITY" : "INFINITY";
        return t == type::F32 ? "(float)" + out : out;
    }

    std::string list(const Expr& e) {
        std::string out;
        for (const ExprIdx a : f_->args_of(e)) out += (out.empty() ? "" : ", ") + value(a, true);
        return out;
    }
    std::string region(const Expr& e) { return e.a == kNone ? "nullptr" : value(e.a, true); }

    std::string new_value(const Expr& e, TypeId t) {
        const auto args = f_->args_of(e);
        const std::string name = type(t);
        const auto fields = [&](const std::vector<Field>& all) {
            std::string out;
            for (std::size_t i = 0; i < args.size(); ++i) out += (i == 0 ? "." : ", .") + field_name(all[i].name) + " = " + value(args[i], true);
            return out;
        };
        switch (e.op) {
        case Op::Struct: return '(' + name + "){" + fields(program_.structs[types_.data(t)].fields) + '}';
        case Op::Case: {
            const EnumCase& c = program_.enums[types_.data(t)].cases[e.index];
            if (program_.is_plain_enum(t)) return case_name(t, e.index);
            return '(' + name + "){" + case_name(t, e.index) + (args.empty() ? "" : ", .as." + field_name(c.name) + " = {" + fields(c.fields) + '}') + '}';
        }
        case Op::Tuple: return '(' + name + "){" + list(e) + '}';
        case Op::Array: return '(' + name + "){" + (args.empty() ? "" : '{' + list(e) + '}') + '}';
        default:
            if (args.empty()) return name + "_new(" + region(e) + ')';
            return name + "_of((" + declare(type(types_.arg(t)), "[]") + "){" + list(e) + "}, " + std::to_string(args.size()) + ", " + region(e) + ", " + here(e.span) + ')';
        }
    }

    std::string binary(const Expr& e, TypeId t, bool bare) {
        const TypeId side = type_of(e.a);
        const std::string op(operator_text(e.tok));
        const auto wrap = [&](const std::string& s) { return bare ? s : '(' + s + ')'; };
        if (t == type::Bool) {
            if (types_.kind(side) == TypeKind::Handle)
                return (e.tok == Tok::BangEqual ? "!" : "") + ("gijk_handle_equal(" + value(e.a, true) + ", " + value(e.b, true) + ')');
            return wrap(value(e.a) + ' ' + op + ' ' + value(e.b));
        }
        if (is_float(t)) {
            if (e.tok == Tok::Percent) return (t == type::F32 ? "fmodf(" : "fmod(") + value(e.a, true) + ", " + value(e.b, true) + ')';
            return wrap(value(e.a) + ' ' + op + ' ' + value(e.b));
        }
        const char* checked = nullptr;
        switch (e.tok) {
        case Tok::Plus: checked = "_add("; break;
        case Tok::Minus: checked = "_sub("; break;
        case Tok::Star: checked = "_mul("; break;
        case Tok::Slash: checked = "_div("; break;
        case Tok::Percent: checked = "_rem("; break;
        case Tok::ShiftLeft: checked = "_shl("; break;
        case Tok::ShiftRight: checked = "_shr("; break;
        default: break;
        }
        const std::string f = "gijk_" + name_of(t);
        if (checked != nullptr) return f + checked + value(e.a, true) + ", " + value(e.b, true) + ", " + here(e.span) + ')';
        if (e.tok == Tok::PlusWrap || e.tok == Tok::MinusWrap || e.tok == Tok::StarWrap)
            return f + (e.tok == Tok::PlusWrap ? "_wrap_add(" : e.tok == Tok::MinusWrap ? "_wrap_sub(" : "_wrap_mul(") + value(e.a, true) + ", " + value(e.b, true) + ')';
        return '(' + type(t) + ")(" + value(e.a) + ' ' + op + ' ' + value(e.b) + ')'; // & | ^
    }

    std::string convert(const Expr& e, TypeId t) {
        const TypeId from = type_of(e.a);
        if (from == t) return value(e.a);
        if (is_float(t)) return '(' + type(t) + ')' + value(e.a);
        return "gijk_" + name_of(t) + (is_float(from) ? "_from_f64(" : is_signed(from) ? "_from_i64(" : "_from_u64(") + value(e.a, true) + ", " + here(e.span) + ')';
    }

    std::string call(const Expr& e) {
        std::vector<TypeId> with;
        for (const TypeId a : std::vector<TypeId>(program_.type_lists[e.type_args])) with.push_back(fill(a));
        const FnDecl& f = program_.functions[e.index];
        if (f.header == kNoIndex) return instance(e.index, with) + '(' + list(e) + ')';
        std::uint64_t texts = 0;
        const auto args = f_->args_of(e);
        for (std::size_t i = 0; i < args.size(); ++i)
            if (f.params[i].type == type::CStr && type_of(args[i]) == type::Str) texts |= std::uint64_t{1} << i;
        return c_function(e.index, texts) + '(' + list(e) + (texts == 0 ? "" : ", " + here(e.span)) + ')';
    }

    std::string show_statement(const Expr& e) {
        const std::string to = e.a == kNone ? "nullptr" : value(e.a, true);
        return show(type_of(e.b), to, value(e.b), here(e.span), false);
    }

    // The code of a check, for its message.
    std::string one_line(Span s) const {
        std::string out;
        for (const char c : sources_.file(s.file).text().substr(s.start, s.end - s.start)) {
            const bool space = c == ' ' || c == '\n' || c == '\r' || c == '\t';
            if (!space || !out.ends_with(' ')) out += space ? ' ' : c;
        }
        return out;
    }

    std::string builtin(const Expr& e, TypeId t) {
        const auto args = f_->args_of(e);
        const auto b = static_cast<Builtin>(e.index);
        const std::string spot = here(e.span);
        // The type that a method belongs to, and the container itself.
        const TypeId self = args.empty() ? TypeId{type::None} : type_of(args[0]);
        const TypeId owner = is_pointer(self) ? types_.arg(self) : self;
        const std::string all = list(e), all_here = all + ", " + spot + ')';
        const auto method = [&](std::string_view what) { return helper(owner, what) + '(' + all + ')'; };
        switch (b) {
        case Builtin::New:
            if (t == type::Region) return "(GijkRegion){}";
            return (t == type::String ? "gijk_string" : type(t)) + "_new(" + region(e) + ')';
        case Builtin::WithCapacity: return (t == type::String ? "gijk_string" : type(t)) + "_with_capacity(" + all + ", " + region(e) + ", " + spot + ')';
        case Builtin::Len:
            if (types_.kind(owner) == TypeKind::Array) return std::to_string(types_.data(owner));
            return member(is_pointer(self) ? follow(value(args[0])) : value(args[0]), "len");
        case Builtin::Clear: return owner == type::String ? "gijk_string_clear(" + all + ')' : method("clear");
        case Builtin::Copy: {
            if (owner == type::Str) return "gijk_str_copy(" + all + ", " + region(e) + ", " + spot + ')';
            if (!is_pointer(self) && types_.kind(t) == TypeKind::List) // a slice
                return helper(types_.arg(self), "copy") + '(' + all + ", " + region(e) + ", " + spot + ')';
            const std::string v = value(args[0]);
            return copy(t, is_pointer(self) ? follow(v) : v, region(e), spot);
        }
        case Builtin::ListAppend: return type(owner) + "_append(" + all_here;
        case Builtin::ListTryAppend: return method("try_append_item");
        case Builtin::ListPop: return method("pop");
        case Builtin::ListGet: case Builtin::ListSwap: {
            const TypeId list_type = types_.kind(owner) == TypeKind::View || types_.kind(owner) == TypeKind::Inout ? types_.arg(owner) : owner;
            const TypeId slice = types_.make(TypeKind::Slice, {types_.arg(list_type)});
            std::string out = slice_of_ref(args[0]);
            for (std::size_t i = 1; i < args.size(); ++i) out += ", " + value(args[i], true);
            return b == Builtin::ListGet ? helper(slice, "get") + '(' + out + ')' : type(slice) + "_swap(" + out + ", " + spot + ')';
        }
        case Builtin::ListSort: case Builtin::ListReverse: case Builtin::ListFind: case Builtin::ListContains: case Builtin::ListJoin: {
            const TypeId list_type = types_.kind(owner) == TypeKind::View || types_.kind(owner) == TypeKind::Inout ? types_.arg(owner) : owner;
            const TypeId item = types_.arg(list_type), slice = types_.make(TypeKind::Slice, {item});
            const std::string items = slice_of_ref(args[0]);
            if (b == Builtin::ListReverse) return type(slice) + "_reverse(" + items + ')';
            if (b == Builtin::ListSort) return helper(slice, "sort") + '(' + items + ", " + spot + ')';
            if (b == Builtin::ListJoin) return helper(slice, "join") + '(' + items + ", " + value(args[1], true) + ", " + spot + ')';
            return helper(slice, b == Builtin::ListFind ? "find" : "contains") + '(' + items + ", " + value(args[1], true) + ')';
        }
        case Builtin::SetInsert: return helper(owner, "add_item") + '(' + all_here;
        case Builtin::SetRemove: return method("remove_item");
        case Builtin::SetUnion: return helper(owner, "union") + '(' + all_here;
        case Builtin::SetCommon: return helper(owner, "common") + '(' + all_here;
        case Builtin::SetWithout: return helper(owner, "without") + '(' + all_here;
        case Builtin::MapInsert: return helper(owner, "insert") + '(' + all_here;
        case Builtin::MapTryInsert: return method("try_insert");
        case Builtin::MapGet: case Builtin::PoolGet: return method("get");
        case Builtin::MapGetMut: case Builtin::PoolGetMut: return method("get_mut");
        case Builtin::MapAdd: return helper(owner, "add") + '(' + all_here;
        case Builtin::MapRemove: case Builtin::PoolRemove: return method("remove");
        case Builtin::MapContains: return method("contains");
        case Builtin::PoolInsert: return type(owner) + "_insert(" + all_here;
        case Builtin::TextLines: return "gijk_str_lines(" + all + ')';
        case Builtin::TextSplit: return args.size() == 1 ? "gijk_str_words(" + all + ')' : "gijk_str_split(" + all_here;
        case Builtin::TextTrim: return "gijk_str_trim(" + all + ')';
        case Builtin::TextContains: return "gijk_str_contains(" + all + ')';
        case Builtin::TextAsStr: return value(args[0]);
        case Builtin::TextPush: return "gijk_string_push(" + all_here;
        case Builtin::TextTryPush: return method("try_push");
        case Builtin::TestTrue: return "gijk_check_true(" + all + ", GIJK_STR(" + quoted(one_line(f_->exprs[args[0]].span)) + "), " + spot + ')';
        case Builtin::TestEqual: return helper(self, "check_equal") + '(' + all_here;
        case Builtin::TestNear: return "gijk_check_near(" + all + ", " + (self == type::F32 ? "true" : "false") + ", " + spot + ')';
        case Builtin::RegionReset: return "gijk_region_reset(" + all + ')';
        case Builtin::RawNull: return '(' + type(t) + ")nullptr";
        case Builtin::RawIsNull: return "gijk_is_null(" + all + ')';
        case Builtin::RawBytes: return helper(t, "of_raw") + '(' + all_here;
        case Builtin::CText: return helper(t, "of_c") + '(' + all + ", " + spot + ')';
        case Builtin::RawOf: {
            const bool behind = types_.kind(self) == TypeKind::View || types_.kind(self) == TypeKind::Inout;
            const TypeKind k = types_.kind(behind ? types_.arg(self) : self);
            const bool text = owner == type::Str || owner == type::String;
            if (!text && k != TypeKind::List && k != TypeKind::Slice && k != TypeKind::Array) return "(void *)" + value(args[0], true);
            const std::string x = value(args[0]);
            return "(void *)" + member(is_pointer(self) ? follow(x) : x, text ? "data" : "items");
        }
        case Builtin::TextFind: return helper(t, "of_place") + "(gijk_str_find(" + all + "))";
        case Builtin::TextStartsWith: return "gijk_str_starts_with(" + all + ')';
        case Builtin::TextEndsWith: return "gijk_str_ends_with(" + all + ')';
        case Builtin::TextReplace: return "gijk_str_replace(" + all_here;
        case Builtin::TextUpper: return "gijk_str_letters(" + all + ", true, " + spot + ')';
        case Builtin::TextLower: return "gijk_str_letters(" + all + ", false, " + spot + ')';
        case Builtin::TextParse: return helper(types_.arg(t), "parse") + '(' + all_here;
        case Builtin::FloatFixed: return "gijk_fixed(" + all_here;
        case Builtin::Print: case Builtin::Format: case Builtin::Convert: return "";
        default: return std::string(std_function(b).c) + '(' + (args.empty() ? "" : all + ", ") + spot + ')';
        }
    }

    // ---- Start of the program ----

    // Every function that can call itself, with its place, for the message when the stack is full. Functions that call
    // nothing more in the list, or that nothing in the list calls, leave it until no more do.
    std::string recursive_functions() {
        std::map<std::string, std::set<std::string>> by; // who calls it
        for (const auto& [from, all] : calls_)
            for (const std::string& to : all) by[to].insert(from);
        std::set<std::string> left = known_;
        std::vector<std::string> look(left.begin(), left.end());
        const auto none_left = [&](const std::set<std::string>& all) {
            return std::none_of(all.begin(), all.end(), [&](const std::string& n) { return left.contains(n); });
        };
        while (!look.empty()) {
            const std::string name = look.back();
            look.pop_back();
            if (!left.contains(name) || (!none_left(calls_[name]) && !none_left(by[name]))) continue;
            left.erase(name);
            look.insert(look.end(), calls_[name].begin(), calls_[name].end());
            look.insert(look.end(), by[name].begin(), by[name].end());
        }
        std::string out = "// Functions that can call themselves.\nstatic const GijkFunction gijk_recursive[] = {\n";
        for (const Instance& i : queue_) {
            if (!left.contains(i.name)) continue;
            const FnDecl& f = program_.functions[i.function];
            const Span at = program_.modules[f.module].ast.span(f.node);
            out += "    {(void (*)(void))" + i.name + ", " + quoted(sources_.file(at.file).name()) + ", " + std::to_string(line_of(at)) + "},\n";
        }
        return out + "    {nullptr, nullptr, 0},\n};\n\n";
    }

    std::string main_function() {
        const std::string start = "int main(int argument_count, char **arguments) {\n    gijk_start(argument_count, arguments, gijk_recursive, sizeof gijk_recursive / sizeof *gijk_recursive - 1);\n";
        if (tests_ == nullptr) return start + ending(program_.main);
        std::string tests, out;
        for (std::size_t i = 0; i < tests_->size(); ++i) {
            const std::string name = global("test " + std::to_string(i), "test_" + std::to_string(i));
            tests += "static int " + name + "(void) {\n" + ending((*tests_)[i]) + '\n';
            out += "    case " + std::to_string(i) + ": return " + name + "();\n";
        }
        return tests + start + "    switch (gijk_test_number()) {\n" + out + "    default: return 2;\n    }\n}\n";
    }
    // Calls a function without parameters and gives the exit code.
    std::string ending(std::uint32_t function) {
        const FnDecl& f = program_.functions[function];
        decl_ = &f;
        with_.clear();
        const std::string name = instance(function, {});
        std::string out;
        if (f.error == type::None) return out + "    " + name + "();\n    return gijk_finish();\n}\n";
        const TypeId result = result_of(f), error = types_.arg(result, 1);
        out += "    " + declare(type(result), "result") + " = " + name + "();\n    if (result.ok) return gijk_finish();\n    GijkString message = gijk_string_new(nullptr);\n";
        if (program_.shows(error)) out += "    " + show(error, "&message", "result.error", "GIJK_HERE", false) + '\n';
        if (needs_drop(error)) out += "    " + drop(error, "result.error") + '\n';
        return out + "    return gijk_failed(&message);\n}\n";
    }

    const std::vector<Function>& all_;
    const std::vector<std::uint32_t>* tests_; // null for a program with `main`
    std::vector<Instance> queue_;
    std::set<std::string> known_;
    std::map<std::string, std::set<std::string>> calls_;
    std::string now_; // the function that is being written
    std::string code_, prototypes_, from_c_;

    // The function that is being written.
    const Function* f_ = nullptr;
    const FnDecl* decl_ = nullptr;
    const Module* module_ = nullptr;
    std::vector<TypeId> with_;
    std::set<std::string> used_names_;
    std::vector<std::string> locals_, flags_; // the C names
    std::map<std::uint32_t, std::string> labels_;
    std::vector<BlockIdx> homes_;
    std::vector<bool> lifted_;
    std::size_t next_comment_ = 0;
    std::uint32_t line_ = 0;
    int depth_ = 0;
    std::string out_;
};

} // namespace

std::string emit_c(Program& program, const SourceManager& sources, const Interner& names, const std::vector<Function>& functions) {
    return Emitter(program, sources, names, functions).run();
}

std::string emit_tests(Program& program, const SourceManager& sources, const Interner& names, const std::vector<Function>& functions,
                       const std::vector<std::uint32_t>& tests) {
    return Emitter(program, sources, names, functions, &tests).run();
}

Library emit_library(Program& program, const SourceManager& sources, const Interner& names, const std::vector<Function>& functions,
                     std::string_view name) {
    return Emitter(program, sources, names, functions).run_library(name);
}

} // namespace gijk
