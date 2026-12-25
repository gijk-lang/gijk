#include "hir/hir.hpp"

#include <array>
#include <bit>
#include <cstdio>

namespace gijk::hir {
namespace {

constexpr std::array kBuiltins = std::to_array<std::string_view>({
    "print", "format", "convert", "new", "with_capacity", "len", "clear", "copy", "append", "try_append", "pop", "get",
    "swap", "sort", "reverse", "find", "contains", "join", "insert", "try_insert", "get", "get_mut", "add", "remove", "contains", "insert", "remove", "union", "common", "without", "lines", "split", "trim", "contains",
    "as_str", "push", "try_push", "insert", "get", "get_mut", "remove", "reset", "is_true", "equal", "near", "find", "starts_with", "ends_with", "replace", "upper", "lower", "parse", "fixed", "rawptr", "null", "is_null", "copy_bytes", "text"});
static_assert(kBuiltins.size() == static_cast<std::size_t>(Builtin::ReadFile));

class Dumper {
public:
    Dumper(const Program& program, const Interner& names, const Function& f) : p_(program), names_(names), f_(f) {}

    std::string run() {
        const FnDecl& d = p_.functions[f_.decl];
        out_ = "fn " + std::string(names_.text(d.name)) + '(';
        for (std::size_t i = 0; i < d.params.size(); ++i) out_ += (i ? ", " : "") + local(static_cast<std::uint32_t>(i)) + ": " + type(d.params[i].type);
        out_ += ") -> " + type(d.result) + (d.error == type::None ? "" : " ! " + type(d.error)) + '\n';
        block(f_.body, 1);
        return std::move(out_);
    }

private:
    std::string type(TypeId t) const { return type_name(p_, names_, t); }
    std::string local(std::uint32_t l) const {
        const LocalVar& v = f_.locals[l];
        return v.hidden ? '%' + v.name + std::to_string(l) : v.name;
    }
    void line(int depth, const std::string& text) { out_ += std::string(static_cast<std::size_t>(depth) * 4, ' ') + text + '\n'; }

    void block(BlockIdx b, int depth) {
        for (const StmtIdx s : f_.blocks[b]) statement(f_.stmts[s], depth);
    }

    void statement(const Stmt& s, int depth) {
        switch (s.kind) {
        case StmtKind::None: return;
        case StmtKind::Declare: return line(depth, "let " + local(s.local) + ": " + type(f_.locals[s.local].type));
        case StmtKind::Init: return line(depth, "let " + local(s.local) + ": " + type(f_.locals[s.local].type) + " = " + expr(s.a));
        case StmtKind::Assign:
            if (s.drop == DropKind::Always) line(depth, "drop " + expr(s.a));
            if (s.drop == DropKind::IfLive) line(depth, "drop " + expr(s.a) + " if it has a value");
            return line(depth, expr(s.a) + " = " + expr(s.b));
        case StmtKind::Eval: return line(depth, expr(s.a));
        case StmtKind::If:
            line(depth, "if " + expr(s.a));
            block(s.then, depth + 1);
            if (s.other != kNone && !f_.blocks[s.other].empty()) {
                line(depth, "else");
                block(s.other, depth + 1);
            }
            return;
        case StmtKind::Loop: line(depth, "loop"); return block(s.then, depth + 1);
        case StmtKind::Count: line(depth, "for " + local(s.local) + " in " + expr(s.a) + ".." + expr(s.b)); return block(s.then, depth + 1);
        case StmtKind::Break: return line(depth, "break");
        case StmtKind::Continue: return line(depth, "continue");
        case StmtKind::Return:
            line(depth, s.a == kNone ? "return" : "return " + expr(s.a));
            if (has_drops(s.then)) {
                line(depth, "after the value is ready");
                block(s.then, depth + 1);
            }
            return;
        case StmtKind::Drop:
            if (s.drop == DropKind::Always) line(depth, "drop " + local(s.local));
            if (s.drop == DropKind::IfLive) line(depth, "drop " + local(s.local) + " if it has a value");
            return;
        case StmtKind::Scope: line(depth, s.label == 0 ? "block" : "block #" + std::to_string(s.label)); return block(s.then, depth + 1);
        case StmtKind::Leave: return line(depth, "leave #" + std::to_string(s.label));
        case StmtKind::Never: return line(depth, "never here");
        }
    }
    bool has_drops(BlockIdx b) const {
        for (const StmtIdx s : f_.blocks[b])
            if (f_.stmts[s].drop != DropKind::Never) return true;
        return false;
    }

    std::string args(const Expr& e) const {
        std::string out;
        for (const ExprIdx a : f_.args_of(e)) out += (out.empty() ? "" : ", ") + expr(a);
        return out;
    }
    std::string in_region(const Expr& e) const { return e.a == kNone ? "" : " using " + expr(e.a); }

    std::string expr(ExprIdx i) const {
        const Expr& e = f_.exprs[i];
        const auto wrapped = [&](const char* name) { return name + ('(' + expr(e.a) + ')'); };
        switch (e.op) {
        case Op::None: return "";
        case Op::Unit: return "nothing";
        case Op::Int: return (e.index ? "-" : "") + std::to_string(e.number);
        case Op::Float: {
            std::array<char, 40> buffer{};
            std::snprintf(buffer.data(), buffer.size(), "%.17g", std::bit_cast<double>(e.number));
            return buffer.data();
        }
        case Op::Bool: return e.index ? "true" : "false";
        case Op::Text: {
            std::string out = "\"";
            for (const char c : f_.texts[e.index]) {
                if (c == '\n') out += "\\n";
                else if (c == '"' || c == '\\') out += std::string("\\") + c;
                else out += c;
            }
            return out + '"';
        }
        case Op::Empty: return "none";
        case Op::Local: return local(e.index);
        case Op::Field: {
            const TypeId t = f_.exprs[e.a].type;
            return expr(e.a) + '.' + std::string(names_.text(p_.structs[p_.types.data(t)].fields[e.index].name));
        }
        case Op::Part: return expr(e.a) + '.' + std::to_string(e.index);
        case Op::CasePart: {
            const EnumCase& c = p_.enums[p_.types.data(f_.exprs[e.a].type)].cases[e.index];
            return expr(e.a) + '.' + std::string(names_.text(c.name)) + '.' + std::string(names_.text(c.fields[e.b].name));
        }
        case Op::SomeValue: return expr(e.a) + ".some";
        case Op::OkValue: return expr(e.a) + ".ok";
        case Op::ErrValue: return expr(e.a) + ".error";
        case Op::Deref: return "*" + expr(e.a);
        case Op::Index: return expr(e.a) + (e.index ? "[" : "[check ") + expr(e.b) + ']';
        case Op::MapKey: return expr(e.a) + ".key[" + expr(e.b) + ']';
        case Op::MapValue: return expr(e.a) + ".value[" + expr(e.b) + ']';
        case Op::Copy: return expr(e.a);
        case Op::Move: return "move " + expr(e.a);
        case Op::View: return "view " + expr(e.a);
        case Op::Inout: return "inout " + expr(e.a);
        case Op::AsStr: return wrapped("as_str");
        case Op::AsSlice: return wrapped("as_slice");
        case Op::Struct: return type(e.type) + '(' + args(e) + ')';
        case Op::Case:
            return type(e.type) + '.' + std::string(names_.text(p_.enums[p_.types.data(e.type)].cases[e.index].name)) + '(' + args(e) + ')';
        case Op::Tuple: return '(' + args(e) + ')';
        case Op::Array: case Op::List: return '[' + args(e) + ']' + in_region(e);
        case Op::Some: return wrapped("some");
        case Op::Ok: return wrapped("ok");
        case Op::Err: return wrapped("error");
        case Op::Neg: return (is_integer(e.type) ? "check -" : "-") + expr(e.a);
        case Op::BitNot: return "~" + expr(e.a);
        case Op::Not: return "not " + expr(e.a);
        case Op::Binary: case Op::TextCompare: {
            const bool checked = is_integer(e.type) && (e.tok == Tok::Plus || e.tok == Tok::Minus || e.tok == Tok::Star || e.tok == Tok::Slash ||
                                                        e.tok == Tok::Percent || e.tok == Tok::ShiftLeft || e.tok == Tok::ShiftRight);
            return (checked ? "check(" : "(") + expr(e.a) + ' ' + std::string(operator_text(e.tok)) + ' ' + expr(e.b) + ')';
        }
        case Op::Convert: return "check " + type(e.type) + '(' + expr(e.a) + ')';
        case Op::And: return '(' + expr(e.a) + " and " + expr(e.b) + ')';
        case Op::Or: return '(' + expr(e.a) + " or " + expr(e.b) + ')';
        case Op::OrElse: return '(' + expr(e.a) + " ?? " + expr(e.b) + ')';
        case Op::IsSome: return wrapped("is_some");
        case Op::IsOk: return wrapped("is_ok");
        case Op::IsCase:
            return expr(e.a) + " is " + std::string(names_.text(p_.enums[p_.types.data(f_.exprs[e.a].type)].cases[e.index].name));
        case Op::Cut: return expr(e.a) + "[check " + expr(e.b) + ".." + expr(e.c) + ']';
        case Op::SliceLen: return expr(e.a) + ".len";
        case Op::Call: return std::string(names_.text(p_.functions[e.index].name)) + '(' + args(e) + ')';
        case Op::Builtin: return std::string(kBuiltins[e.index]) + '(' + args(e) + ')' + in_region(e);
        case Op::Show: return "show(" + (e.a == kNone ? "" : expr(e.a) + ", ") + expr(e.b) + ')';
        case Op::NextPiece: return "next(" + expr(e.a) + ", " + local(e.index) + ')';
        }
        return "";
    }

    const Program& p_;
    const Interner& names_;
    const Function& f_;
    std::string out_;
};

} // namespace

std::string dump(const Program& program, const Interner& names, const Function& f) { return Dumper(program, names, f).run(); }

} // namespace gijk::hir
