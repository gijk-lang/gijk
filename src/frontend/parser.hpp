// Builds the syntax tree of one file, following the grammar in SPEC v0.4.1 section 3.1.
#pragma once

#include "core/diag.hpp"
#include "core/source.hpp"
#include "frontend/ast.hpp"
#include "frontend/token.hpp"

namespace gijk {

// No branch of a tree is deeper than this, so code that walks a tree may use recursion.
inline constexpr std::uint32_t kMaxDepth = 1000;

// Always returns a tree. When diag has no errors, it contains no Error node.
Ast parse(const SourceManager& sources, FileId file, const TokenList& tokens, DiagnosticEngine& diag);

} // namespace gijk
