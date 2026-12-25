// The last look at a program before C is written. The user's mistakes are all reported by now, so anything that is
// found here is a mistake of the compiler: it stops instead of writing C code that could touch freed memory.
#pragma once

#include "hir/hir.hpp"

#include <string>
#include <vector>

namespace gijk::verify {

// What is wrong, for a bug report. Empty when all is well.
//
// - Every number in the program points at something that is there.
// - Nothing changes behind a view.
// - The memory rules and the moves are checked once more, now with the drops that the compiler put in.
// - No value outlives its region: the region checker finds no drop that is still missing.
// - Every drop is decided, and in the way that a new look at the moves decides it.
std::string hir_sanity(Program& program, const SourceManager& sources, const Interner& names, const std::vector<hir::Function>& functions);

} // namespace gijk::verify
