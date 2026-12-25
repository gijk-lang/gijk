// Turns a checked program into one C23 file that people can read. It needs runtime/gijk_rt.h next to it.
#pragma once

#include "core/interner.hpp"
#include "core/source.hpp"
#include "hir/hir.hpp"
#include "sema/program.hpp"

#include <string>
#include <vector>

namespace gijk {

// Only what `main` can reach. Every generic function becomes one C function for each set of types.
// The program has no errors, and `functions` went through check_moves.
std::string emit_c(Program& program, const SourceManager& sources, const Interner& names, const std::vector<hir::Function>& functions);

} // namespace gijk
