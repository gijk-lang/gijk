// Writes a file in the one Gijk layout: ":" blocks, 4 spaces, one blank line between declarations.
#pragma once

#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "frontend/ast.hpp"
#include "frontend/token.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace gijk {

// For a file without errors. Line breaks inside a statement stay where they are.
std::string print(std::string_view text, const TokenList& tokens, const Ast& ast);

// Reads, prints, and reads the result again. Gives nothing when the file has errors, or when the result would not
// have the same tree and the same comments; both are reported to `diag`.
std::optional<std::string> format(const SourceManager& sources, FileId file, Interner& names, DiagnosticEngine& diag);

} // namespace gijk
