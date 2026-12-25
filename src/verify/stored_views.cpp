// Rule 1: `view`, `inout` and `str` may be parameters, variables and results, but nothing stores them.
#include "verify/region_checker.hpp"

#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace gijk::verify {
namespace {

using hir::Expr;
using hir::Function;
using hir::Op;

class StoredViews {
public:
    StoredViews(Program& program, const Interner& names, DiagnosticEngine& diag) : program_(program), types_(program.types), names_(names), diag_(diag) {}

    bool run(const std::vector<Function>& functions) {
        for (const StructDecl& s : program_.structs) fields(s.module, s.fields, "a field");
        for (const EnumDecl& e : program_.enums)
            for (const EnumCase& c : e.cases) fields(e.module, c.fields, "an enum");
        if (told_.empty())
            for (const Function& f : functions) function(f);
        return told_.empty();
    }

private:
    struct Problem {
        TypeId type = type::None; // what cannot be stored; None when all is well
        const char* where = "";
    };

    void fields(std::uint32_t module, const std::vector<Field>& all, const char* where) {
        const Ast& tree = program_.modules[module].ast;
        for (const Field& f : all) {
            const Span at = tree.span(tree.child(f.node, 1));
            if (has_region(f.type)) {
                if (once(at)) diag_.report(msg("E0306"), at, {std::string(names_.text(f.name))});
            } else if (program_.borrows(f.type)) {
                if (once(at)) diag_.report(msg("E0301", "field"), at, {name(looking_part(f.type)), where}).fix(at, name(owned(f.type)));
            }
        }
    }

    void function(const Function& f) {
        const FnDecl& d = program_.functions[f.decl];
        if (d.header != kNoIndex) return; // only plain types
        const Ast& tree = program_.modules[d.module].ast;
        const std::size_t before = told_.size();
        for (const ParamDecl& p : d.params) {
            const Span at = tree.span(tree.child(p.node, 0));
            if (types_.kind(p.type) == TypeKind::Inout && types_.arg(p.type) == type::Region) continue;
            if (has_region(p.type) && once(at)) diag_.report(msg("E0306"), at, {std::string(names_.text(p.name))});
            written(tree, p.type, tree.child(p.node, 1), at);
        }
        const NodeIdx sig = tree.child(d.node, 1);
        written(tree, d.result, tree.child(sig, 3), tree.span(tree.child(sig, 0)));
        for (const Local& l : d.locals) {
            if (l.is_param) continue;
            const bool own = tree.kind(l.node) == NodeKind::Let || tree.kind(l.node) == NodeKind::Var;
            written(tree, l.type, own ? tree.child(l.node, 1) : kNoNode, l.at);
        }
        for (const Expr& e : f.exprs) {
            if (e.op == Op::None || told_.size() != before) continue; // its other uses would say the same
            type(e.type, e.span);
            if (e.op == Op::Move && e.type == type::Region && once(e.span)) {
                const Expr& p = f.exprs[e.a];
                diag_.report(msg("E0306"), e.span, {p.op == Op::Local ? f.locals[p.index].name : "r"});
            }
            if (e.op != Op::Call) continue;
            for (const TypeId a : program_.type_lists[e.type_args])
                if (program_.borrows(a)) report({a, "a general type such as `T`"}, e.span);
        }
    }

    // A type that stands in the program can be corrected there.
    void written(const Ast& tree, TypeId t, NodeIdx node, Span otherwise) {
        const Problem p = problem(t);
        if (p.type == type::None) return;
        const NodeKind k = node == kNoNode ? NodeKind::None : tree.kind(node);
        if (k == NodeKind::None || k == NodeKind::ErrorType) return report(p, otherwise);
        const Span at = tree.span(node);
        if (!once(at)) return;
        std::string better = name(owned(t));
        if (types_.kind(t) == TypeKind::View) better = "view " + name(types_.kind(types_.arg(t)) == TypeKind::Slice ? types_.make(TypeKind::Slice, {owned(types_.arg(types_.arg(t)))}) : owned(types_.arg(t)));
        diag_.report(msg("E0301", "field"), at, {name(p.type), p.where}).fix(at, better);
    }
    void type(TypeId t, Span at) {
        if (const Problem p = problem(t); p.type != type::None) report(p, at);
    }
    void report(const Problem& p, Span at) {
        if (once(at)) diag_.report(msg("E0301"), at, {name(p.type), p.where, name(owned(p.type))});
    }
    bool once(Span s) { return told_.insert({s.file, s.start, s.end}).second; }

    // `?T`, tuples, results and views may have views inside; everything that stays somewhere may not.
    Problem problem(TypeId t) {
        const auto stored = [&](TypeId a, const char* where) { return program_.borrows(a) ? Problem{looking_part(a), where} : problem(a); };
        const auto parts = [&](const char* where) {
            Problem found;
            for (const TypeId a : std::vector<TypeId>(types_.args(t).begin(), types_.args(t).end())) {
                if (found.type == type::None) found = where == nullptr ? problem(a) : stored(a, where);
            }
            return found;
        };
        switch (types_.kind(t)) {
        case TypeKind::List: return parts("a list");
        case TypeKind::Map: return parts("a map");
        case TypeKind::Pool: return parts("a pool");
        case TypeKind::Array: return parts("an array");
        case TypeKind::Slice: return parts("a list");
        case TypeKind::Struct: case TypeKind::Enum: return parts("a general type such as `T`");
        case TypeKind::Inout: return stored(types_.arg(t), "a value that may change");
        case TypeKind::Optional: case TypeKind::Tuple: case TypeKind::Result: case TypeKind::View: return parts(nullptr);
        default: return {};
        }
    }
    bool has_region(TypeId t) const {
        if (t == type::Region) return true;
        for (const TypeId a : types_.args(t))
            if (has_region(a)) return true;
        return false;
    }

    // The part of a type that looks at something: `str` in `?str`.
    TypeId looking_part(TypeId t) const {
        switch (types_.kind(t)) {
        case TypeKind::View: case TypeKind::Inout: case TypeKind::Str: case TypeKind::Pieces: return t;
        default:
            for (const TypeId a : types_.args(t))
                if (program_.borrows(a)) return looking_part(a);
            return t;
        }
    }
    // The same type with values instead of views.
    TypeId owned(TypeId t) {
        switch (types_.kind(t)) {
        case TypeKind::Str: case TypeKind::Pieces: return type::String;
        case TypeKind::View: case TypeKind::Inout: return owned(types_.arg(t));
        case TypeKind::Slice: return types_.make(TypeKind::List, {owned(types_.arg(t))});
        default: break;
        }
        if (types_.args(t).empty()) return t;
        std::vector<TypeId> args(types_.args(t).begin(), types_.args(t).end());
        for (TypeId& a : args) a = owned(a);
        return types_.make(types_.kind(t), types_.data(t), args);
    }
    std::string name(TypeId t) const { return type_name(program_, names_, t); }

    Program& program_;
    TypeTable& types_;
    const Interner& names_;
    DiagnosticEngine& diag_;
    std::set<std::tuple<FileId, std::uint32_t, std::uint32_t>> told_;
};

} // namespace

bool check_stored_views(Program& program, const Interner& names, const std::vector<Function>& functions, DiagnosticEngine& diag) {
    return StoredViews(program, names, diag).run(functions);
}

} // namespace gijk::verify
