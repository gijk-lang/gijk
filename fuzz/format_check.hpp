// What must hold for `gijk fmt` on every valid file. Used by the fuzzer and by the tests.
#pragma once

#include "fmt/printer.hpp"

#include <string>
#include <string_view>

namespace gijk {

// What is wrong with the result of format(), or null when all is well or the file has errors.
// format() itself makes sure that the tree and the comments stay the same.
inline const char* format_problem(std::string_view text) {
    SourceManager sources;
    DiagnosticEngine diag(sources);
    Interner names;
    const FileId file = *sources.add("fuzz.gijk", std::string(text));
    const auto once = format(sources, file, names, diag);
    if (!once) {
        for (const Diagnostic& d : diag.all())
            if (d.info().code == "E0901") return "formatting changes the tree or the comments";
        return nullptr;
    }
    const auto twice = format(sources, *sources.add("again.gijk", *once), names, diag);
    if (!twice) return "the result cannot be formatted";
    if (*once != *twice) return "formatting twice gives another result";
    return nullptr;
}

} // namespace gijk
