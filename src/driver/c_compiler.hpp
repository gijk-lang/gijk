// Turns the C code of a program into a program, with a C compiler of the system.
#pragma once

#include "driver/process.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gijk {

// The text of runtime/gijk_rt.h.
std::string_view runtime_header();

bool write_file(const std::filesystem::path& path, std::string_view text);

// A new folder that only this user can open. It goes away with this object.
class TempFolder {
public:
    static std::optional<TempFolder> make();
    TempFolder(TempFolder&& other) noexcept : path_(std::exchange(other.path_, {})) {}
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    TempFolder& operator=(TempFolder&&) = delete;
    ~TempFolder();

    const std::filesystem::path& path() const { return path_; }

private:
    explicit TempFolder(std::filesystem::path path) : path_(std::move(path)) {}
    std::filesystem::path path_;
};

struct CompileOptions {
    std::string compiler; // empty: the first one that works
    std::string optimize = "-O2";
    bool sanitize = false;
    std::vector<std::string> folders;     // -I
    std::vector<std::string> link;        // -l and -L, in the order they were given
    bool imports_c = false;               // values can be changed through other types
};

enum class CompileResult {
    Done,
    NoCompiler,
    OldCompiler, // it does not know C23
    NoLibrary,   // it does not find the files of the C library
    NoArchiver,
    Failed,
};

// `used` becomes the name of the compiler, or the names that were tried.
CompileResult compile_c(const TempFolder& folder, std::string_view code, const std::filesystem::path& program,
                        const CompileOptions& options, std::string& used);

// Makes a static and a shared library from folder/name.c. `made` becomes their names. The static one is libname.a and the
// shared one libname.so or libname.dylib; on Windows they are name.lib and name.dll, and programs that use the DLL are
// built with name.dll.lib.
CompileResult compile_library(const TempFolder& scratch, const std::filesystem::path& folder, const std::string& name,
                              const CompileOptions& options, std::string& used, std::vector<std::string>& made);

} // namespace gijk
