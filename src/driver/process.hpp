// Starts other programs, on every system in the same way.
#pragma once

#include <string>
#include <vector>

namespace gijk {

inline constexpr int kNotStarted = -1;

// Runs a program and waits for it. The first word is its name or path. Gives its exit code, 128 plus the signal that
// stopped it, or kNotStarted. With `quiet`, everything it prints is thrown away.
int run_program(const std::vector<std::string>& words, bool quiet = false);

} // namespace gijk
