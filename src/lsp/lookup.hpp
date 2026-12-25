// What stands at one place of a program, for "hover" and "go to definition" in an editor.
#pragma once

#include "core/interner.hpp"
#include "core/source.hpp"
#include "sema/program.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace gijk::lsp {

struct Found {
    Span at;                     // the code that this is about
    std::string code;            // "let width: i64"
    std::string about;           // the comment above its declaration
    std::optional<Span> defined; // where its name is declared. Not for the standard library, which has no files
};

// Nothing when no name or value stands there. The program may have mistakes.
std::optional<Found> look_up(const Program& program, const SourceManager& sources, const Interner& names, std::uint32_t module,
                             std::uint32_t offset);

} // namespace gijk::lsp
