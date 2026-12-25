// Declarations as text for people: for `gijk audit` and for editors.
#pragma once

#include "core/interner.hpp"
#include "core/source.hpp"
#include "sema/program.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gijk {

// The comment lines directly above a place, without the `//`.
std::vector<std::string> comment_above(const Module& module, const SourceFile& file, std::uint32_t start);

// "fn area(width: i64) -> i64", with the types that gijk found out.
std::string describe(const Program& program, const Interner& names, const FnDecl& f);
// "struct Point:" and its fields. With `all` also the private ones.
std::string describe(const Program& program, const Interner& names, const StructDecl& s, bool all);
// "enum Shape:" and its cases.
std::string describe(const Program& program, const Interner& names, const EnumDecl& e);
std::string describe(const Program& program, const Interner& names, const EnumCase& c); // "Circle(r: f64)"

} // namespace gijk
