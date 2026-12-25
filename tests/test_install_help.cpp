#include "driver/install_help.hpp"

#include "check.hpp"

#include <string>

using namespace gijk;

int main() {
    const auto linux = [](const std::string& os_release, Missing what = Missing::Compiler) {
        const std::string all = how_to_install(what, System::Linux, os_release);
        const std::size_t from = all.find('`');
        return from == std::string::npos ? std::string("no command") : all.substr(from + 1, all.rfind('`') - from - 1);
    };
    CHECK_SAME(linux("NAME=\"Ubuntu\"\nVERSION_ID=\"24.04\"\nID=ubuntu\nID_LIKE=debian\n"), "sudo apt install clang");
    CHECK_SAME(linux("ID=ubuntu\nID_LIKE=debian\nVERSION_ID=\"22.04\""), "wget https://apt.llvm.org/llvm.sh` and then `sudo bash llvm.sh 18");
    CHECK_SAME(linux("ID=debian\nVERSION_ID=\"12\"\n"), "wget https://apt.llvm.org/llvm.sh` and then `sudo bash llvm.sh 18");
    CHECK_SAME(linux("ID=debian\nVERSION_ID=\"13\"\n"), "sudo apt install clang");
    CHECK_SAME(linux("ID=debian\n"), "sudo apt install clang"); // Debian testing has no number
    CHECK_SAME(linux("ID=linuxmint\nID_LIKE=\"ubuntu debian\"\nVERSION_ID=\"22\"\n"), "sudo apt install clang");
    CHECK_SAME(linux("ID=debian\nVERSION_ID=\"13\"\n", Missing::Library), "sudo apt install libc6-dev");
    CHECK_SAME(linux("ID=fedora\n"), "sudo dnf install clang");
    CHECK_SAME(linux("ID=\"rocky\"\nID_LIKE=\"rhel centos fedora\"\n"), "sudo dnf install clang");
    CHECK_SAME(linux("ID=arch\n"), "sudo pacman -S clang");
    CHECK_SAME(linux("ID=\"opensuse-leap\"\nID_LIKE=\"suse opensuse\"\n"), "sudo zypper install clang");
    CHECK_SAME(linux("ID=alpine\n"), "sudo apk add clang musl-dev");
    CHECK_SAME(linux("ID=other\n"), "no command");
    CHECK_SAME(linux(""), "no command");
    CHECK(how_to_install(Missing::Compiler, System::Mac, "").find("`xcode-select --install`") != std::string::npos);
    CHECK(how_to_install(Missing::Compiler, System::Windows, "").find("`winget install LLVM.LLVM`") != std::string::npos);
    CHECK(how_to_install(Missing::Library, System::Windows, "").find("BuildTools`") != std::string::npos);
    CHECK(!how_to_install(Missing::Compiler).empty());
    return check::result();
}
