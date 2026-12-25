#include "lsp/lookup.hpp"

#include "sema/describe.hpp"

#include <algorithm>
#include <string_view>
#include <vector>

namespace gijk::lsp {

namespace {

class Lookup {
public:
    Lookup(const Program& program, const SourceManager& sources, const Interner& names, std::uint32_t module)
        : program_(program), sources_(sources), names_(names), module_(module), ast_(program.modules[module].ast) {}

    std::optional<Found> at(std::uint32_t offset) {
        path_ = {ast_.root};
        while (true) {
            NodeIdx next = kNoNode;
            for (const NodeIdx c : ast_.children(path_.back()))
                if (c != kNoNode && ast_.span(c).start <= offset && offset < ast_.span(c).end) next = c;
            if (next == kNoNode) break;
            path_.push_back(next);
        }
        const NodeIdx n = path_.back();
        if (ast_.kind(n) == NodeKind::Name) return name(n);
        if (path_.size() > 1 && is_value(n)) return value(n, std::string(source(n)));
        return std::nullopt;
    }

private:
    // The node around the innermost one: 1 is its parent.
    NodeIdx up(std::size_t steps) const { return steps < path_.size() ? path_[path_.size() - 1 - steps] : kNoNode; }
    NodeKind kind_up(std::size_t steps) const { return ast_.kind(up(steps)); }
    const NodeInfo& info(NodeIdx n) const { return program_.modules[module_].info[n]; }
    std::string text(SymId s) const { return std::string(names_.text(s)); }
    std::string type(TypeId t) const { return type_name(program_, names_, t); }
    std::string_view source(Span s) const { return sources_.file(s.file).text().substr(s.start, s.end - s.start); }
    std::string_view source(NodeIdx n) const { return source(ast_.span(n)); }
    static bool known(TypeId t) { return t != type::None && t != type::Error && t != type::Never; }

    bool is_value(NodeIdx n) const {
        switch (ast_.kind(n)) {
        case NodeKind::Number: case NodeKind::Literal: case NodeKind::Text: case NodeKind::RawText: case NodeKind::Array: case NodeKind::Tuple: return true;
        default: return false;
        }
    }
    std::optional<Found> value(NodeIdx n, std::string code) const {
        const NodeInfo& i = info(n);
        const TypeId t = known(i.want) ? i.want : i.type;
        if (!known(t)) return std::nullopt;
        if (code.size() > 60 || code.find('\n') != std::string::npos) code = "this value";
        return Found{ast_.span(n), code + ": " + type(t), "", std::nullopt};
    }

    // Adds the comment above a declaration, and the place of its name.
    Found declared(NodeIdx here, std::string code, std::uint32_t module, NodeIdx whole, NodeIdx its_name) const {
        const Module& m = program_.modules[module];
        Found out{ast_.span(here), std::move(code), "", std::nullopt};
        const Span place = m.ast.span(its_name);
        for (const std::string& line : comment_above(m, sources_.file(place.file), m.ast.span(whole).start)) out.about += (out.about.empty() ? "" : "\n") + line;
        if (!m.is_std && m.header == kNoIndex) out.defined = place;
        return out;
    }
    Found function(NodeIdx here, std::uint32_t index) const {
        const FnDecl& f = program_.functions[index];
        const Ast& tree = program_.modules[f.module].ast;
        return declared(here, describe(program_, names_, f), f.module, f.node, tree.child(signature_of(tree, f.node), 0));
    }
    Found constant(NodeIdx here, std::uint32_t index) const {
        const ConstDecl& c = program_.consts[index];
        const Ast& tree = program_.modules[c.module].ast;
        return declared(here, "let " + text(c.name) + ": " + type(c.type) + " = " + std::string(source(tree.span(tree.child(c.node, 3)))), c.module, c.node, tree.child(c.node, 1));
    }
    std::optional<Found> type_found(NodeIdx here, TypeId t) const {
        const TypeKind k = program_.types.kind(t);
        if (k == TypeKind::Struct) return structure(here, program_.types.data(t));
        if (k == TypeKind::Enum) return enumeration(here, program_.types.data(t));
        return Found{ast_.span(here), type(t), "", std::nullopt};
    }
    Found structure(NodeIdx here, std::uint32_t index) const {
        const StructDecl& s = program_.structs[index];
        return declared(here, describe(program_, names_, s, s.module == module_), s.module, s.node, program_.modules[s.module].ast.child(s.node, 1));
    }
    Found enumeration(NodeIdx here, std::uint32_t index) const {
        const EnumDecl& e = program_.enums[index];
        return declared(here, describe(program_, names_, e), e.module, e.node, program_.modules[e.module].ast.child(e.node, 1));
    }
    std::optional<Found> enum_case(NodeIdx here, TypeId t, std::uint32_t index) const {
        if (program_.types.kind(t) == TypeKind::View || program_.types.kind(t) == TypeKind::Inout) t = program_.types.arg(t);
        if (program_.types.kind(t) == TypeKind::Result) t = program_.types.arg(t);
        if (program_.types.kind(t) != TypeKind::Enum) return std::nullopt;
        const EnumDecl& e = program_.enums[program_.types.data(t)];
        if (index >= e.cases.size()) return std::nullopt;
        const EnumCase& c = e.cases[index];
        return declared(here, text(e.name) + '.' + describe(program_, names_, c), e.module, c.node, program_.modules[e.module].ast.child(c.node, 0));
    }
    std::optional<Found> field(NodeIdx here, TypeId t, SymId name) const {
        while (program_.types.kind(t) == TypeKind::View || program_.types.kind(t) == TypeKind::Inout || program_.types.kind(t) == TypeKind::Optional) t = program_.types.arg(t);
        if (program_.types.kind(t) != TypeKind::Struct) return std::nullopt;
        const StructDecl& s = program_.structs[program_.types.data(t)];
        for (const Field& f : s.fields)
            if (f.name == name) return declared(here, text(s.name) + '.' + text(f.name) + ": " + type(f.type), s.module, f.node, program_.modules[s.module].ast.child(f.node, 0));
        return std::nullopt;
    }
    // The function around this place.
    const FnDecl* around(std::uint32_t offset) const {
        for (const FnDecl& f : program_.functions) {
            if (f.module != module_ || f.node == kNoNode) continue;
            const Span s = ast_.span(f.node);
            if (s.start <= offset && offset < s.end) return &f;
        }
        return nullptr;
    }
    std::optional<Found> local(NodeIdx here, std::uint32_t index) const {
        const FnDecl* f = around(ast_.span(here).start);
        if (f == nullptr || index >= f->locals.size()) return std::nullopt;
        const Local& l = f->locals[index];
        const NodeInfo& i = info(here);
        const TypeId t = i.narrowed ? program_.types.arg(l.type) : l.type;
        return Found{ast_.span(here), std::string(l.is_param ? "" : l.changes ? "var " : "let ") + text(l.name) + (known(t) ? ": " + type(t) : ""), "", l.at};
    }
    std::optional<Found> refers(NodeIdx here, NodeIdx n) const {
        const NodeInfo& i = info(n);
        switch (i.ref) {
        case RefKind::Local: return local(here, i.index);
        case RefKind::Function: return function(here, i.index);
        case RefKind::Const: return constant(here, i.index);
        case RefKind::Type: return type_found(here, i.type);
        case RefKind::Case: return enum_case(here, i.type, i.index);
        case RefKind::Field: return field(here, info(ast_.child(n, 0)).type, ast_.name(ast_.child(n, 1)));
        case RefKind::Builtin: {
            const bool called = ast_.kind(n) == NodeKind::Call;
            return Found{ast_.span(here), std::string(source(here)) + (called ? "()" : "") + (known(i.type) ? (called ? " -> " : ": ") + type(i.type) : ""), "", std::nullopt};
        }
        default: return std::nullopt;
        }
    }
    // A name at the top of a file.
    std::optional<Found> top(NodeIdx here, std::uint32_t module, SymId name) const {
        const auto& all = program_.modules[module].names;
        const auto it = all.find(name);
        if (it == all.end()) return std::nullopt;
        const Declared& d = it->second;
        switch (d.kind) {
        case RefKind::Function: return function(here, d.index);
        case RefKind::Const: return constant(here, d.index);
        case RefKind::Type: return d.is_enum ? enumeration(here, d.index) : structure(here, d.index);
        case RefKind::Module: {
            const Module& m = program_.modules[d.index];
            Found out{ast_.span(here), "import " + std::string(sources_.file(m.file).name()), "", std::nullopt};
            if (m.is_std) out.code = "import std." + m.name;
            else out.defined = Span{m.file, 0, 0};
            return out;
        }
        default: return std::nullopt;
        }
    }
    // The names that every file knows are in the module of the standard library.
    std::optional<Found> top(NodeIdx here, SymId name) const {
        if (std::optional<Found> own = top(here, module_, name)) return own;
        if (program_.modules.size() > 1)
            if (std::optional<Found> common = top(here, 1, name)) return common;
        for (const std::uint32_t h : program_.modules[module_].headers) {
            const CImport& c = program_.headers[h];
            if (c.module == kNoIndex) continue;
            if (std::optional<Found> from_c = top(here, c.module, name)) return from_c;
            if (const auto it = c.aliases.find(name); it != c.aliases.end())
                return Found{ast_.span(here), text(name) + " = " + std::string(source(program_.modules[c.module].ast.span(it->second))), "from " + c.name, std::nullopt};
        }
        return std::nullopt;
    }

    std::optional<Found> name(NodeIdx n) const {
        const NodeIdx parent = up(1);
        const auto is_child = [&](std::size_t i) { return ast_.children(parent).size() > i && ast_.child(parent, i) == n; };
        const std::uint32_t start = ast_.span(n).start;
        switch (ast_.kind(parent)) {
        case NodeKind::FnSig:
            for (std::uint32_t i = 0; i < program_.functions.size(); ++i) {
                const FnDecl& f = program_.functions[i];
                if (f.module == module_ && f.node != kNoNode && signature_of(ast_, f.node) == parent) return function(n, i);
            }
            return std::nullopt;
        case NodeKind::Struct: case NodeKind::Enum: case NodeKind::Const: return top(n, module_, ast_.name(n));
        case NodeKind::Case:
            for (const EnumDecl& e : program_.enums)
                for (const EnumCase& c : e.cases)
                    if (e.module == module_ && c.node == parent) return declared(n, text(e.name) + '.' + describe(program_, names_, c), module_, parent, n);
            return std::nullopt;
        case NodeKind::Field:
            for (const StructDecl& s : program_.structs)
                for (const Field& f : s.fields)
                    if (s.module == module_ && f.node == parent) return declared(n, text(s.name) + '.' + text(f.name) + ": " + type(f.type), module_, parent, n);
            return std::nullopt;
        case NodeKind::Param: case NodeKind::From:
            if (const FnDecl* f = around(start))
                for (const ParamDecl& p : f->params)
                    if (p.name == ast_.name(n)) return Found{ast_.span(n), text(p.name) + ": " + type(p.type), "", ast_.span(ast_.child(p.node, 0))};
            return std::nullopt;
        case NodeKind::Path: return in_path(n, parent);
        case NodeKind::Member:
            if (!is_child(1)) break;
            if (kind_up(2) == NodeKind::Call && ast_.child(up(2), 0) == parent)
                if (std::optional<Found> called = refers(n, up(2))) return called;
            return refers(n, parent);
        case NodeKind::Call:
            if (is_child(0))
                if (std::optional<Found> called = refers(n, parent)) return called;
            break;
        case NodeKind::Generic:
            if (kind_up(2) == NodeKind::Call)
                if (std::optional<Found> called = refers(n, up(2))) return called;
            break;
        case NodeKind::Init: return kind_up(2) == NodeKind::StructValue ? field(n, info(up(2)).type, ast_.name(n)) : std::nullopt;
        case NodeKind::NamedArg:
            if (is_child(0) && info(up(2)).ref == RefKind::Function) {
                const FnDecl& f = program_.functions[info(up(2)).index];
                const Ast& tree = program_.modules[f.module].ast;
                for (const ParamDecl& p : f.params)
                    if (p.name == ast_.name(n)) return declared(n, text(p.name) + ": " + type(p.type), f.module, p.node, tree.child(p.node, 0));
            }
            if (is_child(0)) return std::nullopt;
            break;
        default: break;
        }
        if (std::optional<Found> found = refers(n, n)) return found;
        if (std::optional<Found> found = top(n, ast_.name(n))) return found;
        return value(n, text(ast_.name(n)));
    }

    std::optional<Found> in_path(NodeIdx n, NodeIdx path) const {
        const auto parts = ast_.children(path);
        const auto i = static_cast<std::size_t>(std::find(parts.begin(), parts.end(), n) - parts.begin());
        const NodeIdx around_path = up(2);
        if (ast_.kind(around_path) == NodeKind::CasePattern && i + 1 == parts.size()) {
            if (std::optional<Found> found = refers(n, around_path)) return found;
            return refers(n, n);
        }
        if (ast_.kind(around_path) == NodeKind::Import) return top(n, module_, ast_.name(parts.back()));
        if (i == 0) {
            if (std::optional<Found> found = top(n, ast_.name(n))) return found;
            return Found{ast_.span(n), std::string(source(n)), "", std::nullopt}; // i64, List, or a T of this function
        }
        const auto& all = program_.modules[module_].names;
        const auto first = all.find(ast_.name(parts[0]));
        if (i == 1 && first != all.end() && first->second.kind == RefKind::Module) return top(n, first->second.index, ast_.name(n));
        return std::nullopt;
    }

    const Program& program_;
    const SourceManager& sources_;
    const Interner& names_;
    std::uint32_t module_;
    const Ast& ast_;
    std::vector<NodeIdx> path_; // from the root to the innermost node
};

} // namespace

std::optional<Found> look_up(const Program& program, const SourceManager& sources, const Interner& names, std::uint32_t module,
                             std::uint32_t offset) {
    const Module& m = program.modules[module];
    if (m.ast.size() == 0 || m.info.size() != m.ast.size()) return std::nullopt;
    if (std::optional<Found> found = Lookup(program, sources, names, module).at(offset)) return found;
    return offset == 0 ? std::nullopt : Lookup(program, sources, names, module).at(offset - 1); // directly behind a name
}

} // namespace gijk::lsp
