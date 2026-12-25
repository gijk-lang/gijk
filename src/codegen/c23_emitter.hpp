// Turns a checked program into one C23 file that people can read. It needs runtime/gijk_rt.h next to it.
#pragma once

#include "core/interner.hpp"
#include "core/source.hpp"
#include "hir/hir.hpp"
#include "sema/program.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace gijk {

// Only what `main` can reach. Every generic function becomes one C function for each set of types.
// The program has no errors, and `functions` went through check_moves.
std::string emit_c(Program& program, const SourceManager& sources, const Interner& names, const std::vector<hir::Function>& functions);

// A program for `gijk test`. Its first argument is the place in `tests` of the function to run.
std::string emit_tests(Program& program, const SourceManager& sources, const Interner& names, const std::vector<hir::Function>& functions,
                       const std::vector<std::uint32_t>& tests);

// Every function with @export_c, and what they reach. `name` is the name of the files: name.h and name.c.
struct Library {
    std::string header; // C99 and C++
    std::string code;   // C23, needs the header and runtime/gijk_rt.h next to it
};
Library emit_library(Program& program, const SourceManager& sources, const Interner& names, const std::vector<hir::Function>& functions,
                     std::string_view name);

} // namespace gijk
