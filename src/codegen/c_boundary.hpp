// One function with @export_c: what C sees, and the C function that checks everything before Gijk code runs.
#pragma once

#include "codegen/c_types.hpp"

#include <string>

namespace gijk::c {

struct CFunction {
    std::string prototype; // with its comments, for the header
    std::string code;
    bool gives_memory = false; // C must free the result
};

// `inner` is the C name of the function itself, and `give_back` the one that frees memory.
CFunction export_function(Types& c, Program& program, const SourceManager& sources, const Interner& names, const FnDecl& f,
                          const std::string& inner, const std::string& give_back);

} // namespace gijk::c
