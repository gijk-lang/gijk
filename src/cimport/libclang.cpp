#include "cimport/libclang.hpp"

#include <cstdlib>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace gijk {
namespace {

#ifdef _WIN32
void* open(const std::string& path) { return reinterpret_cast<void*>(LoadLibraryExA(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)); }
void* find(void* library, const char* name) { return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(library), name)); }
#else
void* open(const std::string& path) { return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL); }
void* find(void* library, const char* name) { return dlsym(library, name); }
#endif

std::vector<std::string> places() {
    std::vector<std::string> out;
    if (const char* const own = std::getenv("GIJK_LIBCLANG"); own != nullptr && *own != '\0') out.emplace_back(own);
#if defined(_WIN32)
    out.emplace_back("C:\\Program Files\\LLVM\\bin\\libclang.dll");
#elif defined(__APPLE__)
    out.emplace_back("/Library/Developer/CommandLineTools/usr/lib/libclang.dylib");
    out.emplace_back("/Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib/libclang.dylib");
    for (const char* brew : {"/opt/homebrew", "/usr/local"}) out.push_back(std::string(brew) + "/opt/llvm/lib/libclang.dylib");
#else
    // Debian and Ubuntu, Fedora, and the others.
    constexpr int kNewest = 30, kOldest = 16;
    for (int v = kNewest; v >= kOldest; --v) out.push_back("/usr/lib/llvm-" + std::to_string(v) + "/lib/libclang.so.1");
    for (int v = kNewest; v >= kOldest; --v) out.push_back("libclang-" + std::to_string(v) + ".so.1"); // Ubuntu 26.04 only has this one
    for (int v = kNewest; v >= kOldest; --v) out.push_back("libclang.so." + std::to_string(v));
    out.emplace_back("libclang.so");
#endif
    return out;
}

Libclang load() {
    for (const std::string& path : places()) {
        void* const library = open(path);
        if (library == nullptr) continue;
        Libclang out;
        out.found = true;
#define X(name) \
    out.name = reinterpret_cast<decltype(out.name)>(find(library, "clang_" #name)); \
    out.found = out.found && out.name != nullptr;
        GIJK_LIBCLANG(X)
#undef X
        if (out.found) return out; // it stays loaded until gijk ends
    }
    return {};
}

} // namespace

const Libclang& lib() {
    static const Libclang loaded = load();
    return loaded;
}

} // namespace gijk
