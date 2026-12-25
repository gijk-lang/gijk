// Gives every value a type and every name a meaning, and reports what does not fit.
#pragma once

#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "sema/program.hpp"
#include "sema/resolver.hpp"

namespace gijk {

// Reads the program that starts in `main`, with all its imports, and checks names and types.
// Without errors in `diag`, every type in the result is known. Needs `pub fn main()` when `needs_main` is set.
// Imports are looked up in `root`, a folder with its "/". Without it, that is the folder of `main`.
Program analyze(SourceManager& sources, FileId main, Interner& names, DiagnosticEngine& diag, FileReader read,
                bool needs_main, HeaderReader read_header = nullptr, std::optional<std::string> root = std::nullopt);

} // namespace gijk
