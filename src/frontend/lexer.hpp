// Turns the text of one file into tokens, following SPEC v0.4.1 sections 3.1 and 3.2.
#pragma once

#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "frontend/token.hpp"

namespace gijk {

// Always returns a list the parser can walk, whatever the file contains: every BlockStart has its BlockEnd,
// every bracket and text is closed, and the last token is Eof. Mistakes are reported to `diag`.
TokenList lex(const SourceManager& sources, FileId file, Interner& names, DiagnosticEngine& diag);

} // namespace gijk
