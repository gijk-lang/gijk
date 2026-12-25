#include "sema/root.hpp"

#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"

#include <algorithm>
#include <vector>

namespace gijk {

std::string folder_of(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return std::string(path.substr(0, slash == std::string_view::npos ? 0 : slash + 1));
}

std::string find_root(const std::string& path, const std::string& text, const std::string& top, const FileReader& read) {
    const std::string own = folder_of(path);
    SourceManager sources;
    Interner names;
    DiagnosticEngine diag(sources);
    const std::optional<FileId> file = sources.add(path, text);
    if (!file) return own;
    const TokenList tokens = lex(sources, *file, names, diag);
    const Ast ast = parse(sources, *file, tokens, diag);
    std::vector<std::string> imports;
    for (const NodeIdx n : ast.children(ast.root)) {
        if (ast.kind(n) != NodeKind::Import || ast.kind(ast.child(n, 0)) != NodeKind::Path) continue;
        std::string name;
        for (const NodeIdx part : ast.children(ast.child(n, 0))) name += (name.empty() ? "" : "/") + std::string(names.text(ast.name(part)));
        if (name != "std" && !name.starts_with("std/")) imports.push_back(name + ".gijk");
    }
    for (std::string root = own; root.starts_with(top);) {
        if (std::all_of(imports.begin(), imports.end(), [&](const std::string& i) { return read(root + i).has_value(); })) return root;
        if (root.empty()) break;
        const std::string above = folder_of(std::string_view(root).substr(0, root.size() - 1));
        if (above.size() >= root.size()) break;
        root = above;
    }
    return own;
}

} // namespace gijk
