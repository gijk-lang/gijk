// What a function with @export_c looks like to C.
#pragma once

#include "core/diag.hpp"
#include "core/interner.hpp"
#include "sema/program.hpp"

#include <cstdint>
#include <vector>

namespace gijk {

enum class CForm : std::uint8_t {
    None,    // C has nothing like it
    Void,
    Plain,   // the same bytes in both languages: numbers, bool, enums without values, structs of those
    Handle,  // uint64_t
    Text,    // str: const char * and size_t
    Slice,   // view [T] and inout [T]: a pointer and size_t
    Pointer, // view T and inout T: a pointer
    // Only results
    OwnedText, // String: new memory that belongs to the C code
    OwnedList, // List<T>: the same
};

// The same bytes in both languages, also inside other values.
bool is_c_plain(Program& program, TypeId t);
CForm parameter_form(Program& program, TypeId t);
CForm result_form(Program& program, TypeId t); // without `?` and the error

// The parameters that a result looks at.
std::vector<std::uint32_t> looked_at(const Program& program, const FnDecl& f);

// Reports every function with @export_c that C could not call.
void check_exports(Program& program, const Interner& names, DiagnosticEngine& diag);

} // namespace gijk
