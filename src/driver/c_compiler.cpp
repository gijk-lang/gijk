#include "driver/c_compiler.hpp"

#include <fstream>
#include <random>
#include <system_error>
#include <vector>

namespace gijk {
namespace fs = std::filesystem;

namespace {
constexpr unsigned char kRuntime[] = {
#include "runtime_bytes.inc"
};
} // namespace

std::string_view runtime_header() { return {reinterpret_cast<const char*>(kRuntime), sizeof kRuntime}; }

bool write_file(const fs::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    return !out.fail();
}

std::optional<TempFolder> TempFolder::make() {
    std::error_code error;
    const fs::path parent = fs::temp_directory_path(error);
    if (error) return std::nullopt;
    std::random_device random;
    for (int i = 0; i < 20; ++i) {
        const fs::path path = parent / ("gijk-" + std::to_string(random()) + std::to_string(random()));
        if (!fs::create_directory(path, error)) continue; // false when it is there already
        TempFolder folder(path);
        fs::permissions(path, fs::perms::owner_all, error);
        if (error) return std::nullopt;
        return folder;
    }
    return std::nullopt;
}

TempFolder::~TempFolder() {
    std::error_code ignored;
    if (!path_.empty()) fs::remove_all(path_, ignored);
}

namespace {

constexpr int kNewestClang = 30, kOldestClang = 18, kNewestGcc = 25, kOldestGcc = 13;

// The names that a C compiler can have on this system, the best one first.
std::vector<std::string> compiler_names() {
    std::vector<std::string> out{"clang", "gcc", "cc"};
#ifdef _WIN32
    out.insert(out.begin() + 1, "C:\\Program Files\\LLVM\\bin\\clang.exe"); // its installer does not change PATH
#else
    for (int v = kNewestClang; v >= kOldestClang; --v) out.push_back("clang-" + std::to_string(v));
    for (int v = kNewestGcc; v >= kOldestGcc; --v) out.push_back("gcc-" + std::to_string(v));
#endif
    return out;
}

// The compiler with every flag that all code gets. Without one that works, `why` says what is missing.
std::vector<std::string> compiler(const TempFolder& folder, const CompileOptions& options, std::string& used, CompileResult& why) {
    why = CompileResult::Failed;
    const fs::path probe = folder.path() / "probe.c", plain = folder.path() / "plain.c";
    if (!write_file(probe, "#include <stdio.h>\ntypeof(nullptr) *gijk_probe = nullptr;\n") ||
        !write_file(plain, "typeof(nullptr) *gijk_probe = nullptr;\n"))
        return {};
    why = CompileResult::NoCompiler;

    // C23 has two names: compilers from before the standard was final call it c2x.
    std::vector<std::string> names{options.compiler};
    if (options.compiler.empty()) names = compiler_names();
    std::vector<std::string> command;
    used.clear();
    for (const std::string& name : names) {
        for (const char* standard : {"-std=c23", "-std=c2x"})
            if (command.empty() && run_program({name, standard, "-fsyntax-only", probe.string()}, true) == 0) command = {name, standard};
        if (!command.empty()) {
            used = name;
            break;
        }
    }
    if (command.empty()) { // which name says most about the reason?
        for (const std::string& name : names) {
            if (run_program({name, "--version"}, true) != 0) continue;
            used = name;
            why = CompileResult::OldCompiler;
            for (const char* standard : {"-std=c23", "-std=c2x"})
                if (run_program({name, standard, "-fsyntax-only", plain.string()}, true) == 0) why = CompileResult::NoLibrary;
            if (why == CompileResult::NoLibrary) break;
        }
        if (why == CompileResult::NoCompiler) used = options.compiler.empty() ? "`clang`, `gcc` and `cc`" : '`' + options.compiler + '`';
        return command;
    }

    // -ffp-contract=off: a * b + c gives the same number on every machine. -w: warnings are for people who write C.
    for (const char* flag : {"-ffp-contract=off", "-w"}) command.emplace_back(flag);
    command.push_back(options.optimize);
    if (options.optimize == "-O0" || options.sanitize) command.emplace_back("-g");
    if (options.sanitize)
        for (const char* flag : {"-fsanitize=address,undefined", "-fno-sanitize-recover=all"}) command.emplace_back(flag);
    if (options.imports_c) command.emplace_back("-fno-strict-aliasing");
    for (const std::string& f : options.folders) command.push_back("-I" + f);
#ifdef __linux__
    command.emplace_back("-fstack-clash-protection"); // a large function cannot step over the end of the stack
#endif
    return command;
}

bool runs(std::vector<std::string> command, const std::vector<std::string>& more) {
    command.insert(command.end(), more.begin(), more.end());
    return run_program(command) == 0;
}

} // namespace

CompileResult compile_c(const TempFolder& folder, std::string_view code, const fs::path& program, const CompileOptions& options, std::string& used) {
    const fs::path source = folder.path() / "program.c";
    if (!write_file(source, code) || !write_file(folder.path() / "gijk_rt.h", runtime_header())) return CompileResult::Failed;
    CompileResult why = CompileResult::Done;
    const std::vector<std::string> command = compiler(folder, options, used, why);
    if (command.empty()) return why;
    std::vector<std::string> rest{source.string(), "-o", program.string()};
#ifdef _WIN32
    rest.insert(rest.end(), options.link.begin(), options.link.end());
#else
    rest.insert(rest.end(), options.link.begin(), options.link.end());
    rest.emplace_back("-lm");
#endif
    return runs(command, rest) ? CompileResult::Done : CompileResult::Failed;
}

CompileResult compile_library(const TempFolder& scratch, const fs::path& folder, const std::string& name, const CompileOptions& options,
                              std::string& used, std::vector<std::string>& made) {
    CompileResult why = CompileResult::Done;
    const std::vector<std::string> command = compiler(scratch, options, used, why);
    if (command.empty()) return why;
    const std::string source = (folder / (name + ".c")).string(), object = (scratch.path() / (name + ".o")).string();
#ifdef _WIN32
    const std::string fixed = name + ".lib", shared = name + ".dll";
    if (!runs(command, {"-c", source, "-o", object})) return CompileResult::Failed;
    std::vector<std::string> link{"-shared", "-DGIJK_DLL", source, "-o", (folder / shared).string(), "-Xlinker", "/IMPLIB:" + (folder / (shared + ".lib")).string()};
    link.insert(link.end(), options.link.begin(), options.link.end());
    if (!runs(command, link))
        return CompileResult::Failed;
    made = {fixed, shared, shared + ".lib"};
    const std::string out = "/OUT:" + (folder / fixed).string();
    const std::vector<std::vector<std::string>> archivers{{"llvm-lib", "/NOLOGO", out}, {"lib", "/NOLOGO", out}};
#else
#ifdef __APPLE__
    const std::string shared = "lib" + name + ".dylib";
    const std::vector<std::string> kind{"-dynamiclib", "-install_name", "@rpath/" + shared};
#else
    const std::string shared = "lib" + name + ".so";
    const std::vector<std::string> kind{"-shared", "-Wl,-soname," + shared};
#endif
    const std::string fixed = "lib" + name + ".a";
    if (!runs(command, {"-c", "-fPIC", "-fvisibility=hidden", source, "-o", object})) return CompileResult::Failed;
    std::vector<std::string> link{object, "-o", (folder / shared).string()};
    link.insert(link.end(), options.link.begin(), options.link.end());
    link.emplace_back("-lm");
    link.insert(link.begin(), kind.begin(), kind.end());
    if (!runs(command, link)) return CompileResult::Failed;
    made = {fixed, shared};
    const std::string out = (folder / fixed).string();
    const std::vector<std::vector<std::string>> archivers{{"ar", "rcs", out}, {"llvm-ar", "rcs", out}};
#endif
    std::error_code ignored;
    fs::remove(folder / fixed, ignored); // `ar` would add to an old one
    used.clear();
    for (std::vector<std::string> archiver : archivers) {
        used += (used.empty() ? "`" : " and `") + archiver[0] + '`';
        archiver.push_back(object);
        const int code = run_program(archiver);
        if (code == 0) return CompileResult::Done;
        if (code != kNotStarted) return CompileResult::Failed;
    }
    return CompileResult::NoArchiver;
}

} // namespace gijk
