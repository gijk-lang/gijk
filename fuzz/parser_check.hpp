// What must hold for the tree of every input, valid or not. Used by the fuzzer and by tests/test_parser.cpp.
#pragma once

#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace gijk {

// What is wrong with the result of parse(), or null when all is well.
inline const char* parser_problem(std::string_view text) {
    SourceManager sources;
    const FileId file = *sources.add("fuzz.gijk", std::string(text));
    DiagnosticEngine diag(sources);
    Interner names;
    const Ast ast = parse(sources, file, lex(sources, file, names, diag), diag);
    if (ast.kind(ast.root) != NodeKind::File) return "the root is not a File";

    struct Visit {
        NodeIdx node;
        std::uint32_t depth;
    };
    std::vector<Visit> todo{{ast.root, 1}};
    std::vector<bool> seen(ast.size());
    while (!todo.empty()) {
        const auto [node, depth] = todo.back();
        todo.pop_back();
        if (depth > kMaxDepth) return "the tree is too deep";
        if (seen[node]) return "a node has two parents";
        seen[node] = true;
        const Span span = ast.span(node);
        if (span.end < span.start || span.end > text.size()) return "a span leaves the file";
        if (ast.kind(node) == NodeKind::Error && !diag.has_errors()) return "an Error node without a message";
        std::uint32_t at = span.start;
        for (const NodeIdx child : ast.children(node)) {
            if (child == kNoNode) continue;
            const Span c = ast.span(child);
            if (!diag.has_errors() && (c.start < at || c.end > span.end)) return "children overlap or leave their parent";
            at = c.end;
            todo.push_back({child, depth + 1});
        }
    }
    if (diag.has_errors() && text.size() < 200 && diag.render_terminal().empty()) return "no output";
    return nullptr;
}

} // namespace gijk
