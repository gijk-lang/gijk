// What to type to get a C compiler on this system.
#pragma once

#include <string>
#include <string_view>

namespace gijk {

enum class System { Linux, Mac, Windows };
enum class Missing {
    Compiler, // there is none, or it is too old
    Library,  // the compiler is there, but not the files of the C library
};

// One line for a help text. `os_release` is the text of /etc/os-release on Linux.
std::string how_to_install(Missing what, System system, std::string_view os_release);
std::string how_to_install(Missing what); // on this computer

} // namespace gijk
