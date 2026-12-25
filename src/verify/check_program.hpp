// All checks after names and types, in their order.
#pragma once

#include "hir/hir.hpp"

#include <vector>

namespace gijk::verify {

// Turns a program without errors into small steps and checks them. Without errors in `diag` afterwards, the result is
// ready for the C emitter.
std::vector<hir::Function> check_program(Program& program, const SourceManager& sources, const Interner& names, DiagnosticEngine& diag);

} // namespace gijk::verify
