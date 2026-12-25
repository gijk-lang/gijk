// The part of the standard library that is written in Gijk. It is compiled together with every program.
#pragma once

#include <string_view>

namespace gijk {

// Names that every file knows.
inline constexpr std::string_view kStdCore = R"gijk(
// Why a file could not be read.
pub enum FileError:
    NotFound(path: String)
    NotAllowed(path: String)
    NotText(path: String)
    Failed(path: String)

// There was not enough memory.
pub enum AllocError:
    OutOfMemory

// An error that is only a message for people. In a function that returns `T ! Error`, every other error turns into one.
// Good for scripts and for `main`. A library names its own error type, so that callers can tell errors apart.
pub struct Error:
    pub message: String

// Reads a whole file. `std.fs` and `std.io` offer it.
pub fn read_text_file(path: str) -> String ! FileError:
    var text = String.new()
    let status = read_file_into(path, inout text)
    if status == 0:
        return text
    if status == 1:
        return FileError.NotFound(path.copy())
    if status == 2:
        return FileError.NotAllowed(path.copy())
    if status == 3:
        return FileError.NotText(path.copy())
    return FileError.Failed(path.copy())
)gijk";

inline constexpr std::string_view kStdFs = R"gijk(
pub fn read_text(path: str) -> String ! FileError:
    return try read_text_file(path)
)gijk";

inline constexpr std::string_view kStdIo = R"gijk(
pub fn read_file(path: str) -> String ! FileError:
    return try read_text_file(path)
)gijk";

} // namespace gijk
