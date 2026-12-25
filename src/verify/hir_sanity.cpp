#include "verify/hir_sanity.hpp"

#include "core/diag.hpp"
#include "verify/region_checker.hpp"

#include <algorithm>

namespace gijk::verify {
namespace {

using namespace hir;

// Empty when every index of the function is inside its table and every block is used once at most.
std::string bad_index(const Program& program, const Function& f) {
    const auto expr = [&](ExprIdx e) { return e < f.exprs.size(); };
    const auto local = [&](std::uint32_t l) { return l < f.locals.size(); };
    if (f.decl >= program.functions.size()) return "the function has no declaration";
    for (const Expr& e : f.exprs) {
        if (std::size_t{e.first} + e.count > f.args.size()) return "an argument is missing";
        if (!expr(e.a) || !(expr(e.b) || e.op == Op::CasePart) || !expr(e.c)) // the b of a CasePart is a plain number
            return "an expression is missing";
        if ((e.op == Op::Local || e.op == Op::NextPiece) && !local(e.index)) return "a variable is missing";
        if (e.op == Op::Text && e.index >= f.texts.size()) return "a text is missing";
        if (e.op == Op::Call && e.index >= program.functions.size()) return "a function is missing";
    }
    for (const ExprIdx a : f.args)
        if (!expr(a)) return "an argument is missing";
    std::vector<bool> used(f.blocks.size());
    const auto block = [&](BlockIdx b) {
        if (b == kNone) return true;
        if (b >= f.blocks.size() || used[b]) return false;
        used[b] = true;
        return true;
    };
    if (!block(f.body)) return "the body is missing";
    for (const std::vector<StmtIdx>& b : f.blocks)
        for (const StmtIdx i : b) {
            if (i >= f.stmts.size()) return "a statement is missing";
            const Stmt& s = f.stmts[i];
            if (!expr(s.a) || !expr(s.b)) return "an expression is missing";
            if (!block(s.then) || !block(s.other)) return "a block is missing or used twice";
            const bool names_one = s.kind == StmtKind::Declare || s.kind == StmtKind::Init || s.kind == StmtKind::Count || s.kind == StmtKind::Drop;
            if (names_one && !local(s.local)) return "a variable is missing";
        }
    return "";
}

// Nothing changes behind a view. The memory rules rely on it, but the checker of types is the one that makes sure.
bool changes_a_view(const Program& program, const Function& f) {
    const auto behind_view = [&](ExprIdx place) {
        for (ExprIdx e = place; e != kNone;) {
            const Expr& x = f.exprs[e];
            switch (x.op) {
            case Op::Deref: case Op::Index: case Op::MapKey: case Op::MapValue:
                if (program.types.kind(f.exprs[x.a].type) == TypeKind::View) return true;
                [[fallthrough]];
            case Op::Field: case Op::Part: case Op::CasePart: case Op::SomeValue: case Op::OkValue: case Op::ErrValue: e = x.a; break;
            default: return false;
            }
        }
        return false;
    };
    return std::any_of(f.exprs.begin(), f.exprs.end(), [&](const Expr& e) { return e.op == Op::Inout && behind_view(e.a); }) ||
           std::any_of(f.stmts.begin(), f.stmts.end(), [&](const Stmt& s) { return s.kind == StmtKind::Assign && behind_view(s.a); });
}

// The two are the same function, and `again` comes from checking it once more.
std::string difference(const Function& f, const Function& again) {
    if (again.stmts.size() != f.stmts.size()) return "a value would outlive its region";
    for (std::size_t i = 0; i < f.stmts.size(); ++i) {
        const Stmt& s = f.stmts[i];
        if (s.kind != StmtKind::Drop && s.kind != StmtKind::Assign) continue;
        if (s.drop != again.stmts[i].drop) return "a drop is decided wrongly";
        if (s.kind == StmtKind::Drop && s.drop == DropKind::IfLive && !f.locals[s.local].flag) return "a drop needs a flag that is not there";
    }
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (f.locals[i].flag != again.locals[i].flag) return "a flag is missing";
    return "";
}

} // namespace

std::string hir_sanity(Program& program, const SourceManager& sources, const Interner& names, const std::vector<Function>& functions) {
    const auto in = [&](const Function& f, const std::string& what) {
        return f.decl < program.functions.size() ? std::string(names.text(program.functions[f.decl].name)) + ": " + what : what;
    };
    for (const Function& f : functions)
        if (const std::string what = bad_index(program, f); !what.empty()) return in(f, what);

    for (const Function& f : functions)
        if (changes_a_view(program, f)) return in(f, "something changes behind a view");

    DiagnosticEngine diag(sources); // what it finds is for the bug report, not for the user
    std::vector<Function> again = functions;
    check_moves(program, names, again, diag);
    if (!diag.has_errors() && check_stored_views(program, names, again, diag)) check_regions(program, sources, names, again, diag);
    if (diag.has_errors()) return "the second check found " + std::string(diag.all()[0].info().code);

    for (std::size_t i = 0; i < functions.size(); ++i)
        if (const std::string what = difference(functions[i], again[i]); !what.empty()) return in(functions[i], what);
    return "";
}

} // namespace gijk::verify
