#include "driver/install_help.hpp"

#include <cstdlib>
#include <fstream>
#include <iterator>

namespace gijk {

namespace {

// The value after a name such as "ID", without quotes.
std::string_view value(std::string_view text, std::string_view name) {
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        if (line.size() > name.size() && line.starts_with(name) && line[name.size()] == '=') {
            line.remove_prefix(name.size() + 1);
            if (line.size() >= 2 && line.front() == '"' && line.back() == '"') line = line.substr(1, line.size() - 2);
            return line;
        }
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return {};
}

} // namespace

std::string how_to_install(Missing what, System system, std::string_view os_release) {
    if (system == System::Mac) return "install the tools of Apple: `xcode-select --install`";
    if (system == System::Windows) {
        if (what == Missing::Compiler) return "install clang: `winget install LLVM.LLVM`, and then open a new terminal";
        return "install \"Desktop development with C++\" with `winget install Microsoft.VisualStudio.2022.BuildTools`";
    }
    const std::string_view id = value(os_release, "ID"), like = value(os_release, "ID_LIKE");
    const auto is = [&](std::string_view name) { return id == name || (" " + std::string(like) + " ").find(" " + std::string(name) + " ") != std::string::npos; };
    const bool compiler = what == Missing::Compiler;
    if (is("debian")) { // and Ubuntu, Mint, ...
        if (!compiler) return "install the files of the C library: `sudo apt install libc6-dev`";
        const int version = std::atoi(std::string(value(os_release, "VERSION_ID")).c_str());
        if ((id == "ubuntu" && version < 24) || (id == "debian" && version > 0 && version < 13)) // their own clang is too old
            return "install clang 18: `wget https://apt.llvm.org/llvm.sh` and then `sudo bash llvm.sh 18`";
        return "install clang: `sudo apt install clang`";
    }
    if (is("fedora") || is("rhel")) return compiler ? "install clang: `sudo dnf install clang`" : "install the files of the C library: `sudo dnf install glibc-devel`";
    if (is("arch")) return compiler ? "install clang: `sudo pacman -S clang`" : "install the files of the C library: `sudo pacman -S glibc`";
    if (is("suse")) return compiler ? "install clang: `sudo zypper install clang`" : "install the files of the C library: `sudo zypper install glibc-devel`";
    if (is("alpine")) return compiler ? "install clang: `sudo apk add clang musl-dev`" : "install the files of the C library: `sudo apk add musl-dev`";
    return compiler ? "install clang 18 or newer, with the program that installs software on your system"
                    : "install the files for building C programs, with the program that installs software on your system";
}

std::string how_to_install(Missing what) {
#if defined(_WIN32)
    return how_to_install(what, System::Windows, "");
#elif defined(__APPLE__)
    return how_to_install(what, System::Mac, "");
#else
    std::ifstream in("/etc/os-release", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return how_to_install(what, System::Linux, text);
#endif
}

} // namespace gijk
