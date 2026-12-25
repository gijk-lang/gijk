// Starts other programs, on every system in the same way.
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace gijk {

inline constexpr int kNotStarted = -1;

// Runs a program and waits for it. The first word is its name or path. Gives its exit code, 128 plus the signal that
// stopped it, or kNotStarted. With `quiet`, everything it prints is thrown away.
int run_program(const std::vector<std::string>& words, bool quiet = false);

// Like run_program, for several threads at once. The program reads nothing, and everything it prints goes into the new file
// `output`.
int run_program_into(const std::vector<std::string>& words, const std::string& output);

// Calls work(0), work(1) up to work(count - 1), several at the same time.
void in_parallel(std::size_t count, const std::function<void(std::size_t)>& work);

} // namespace gijk
