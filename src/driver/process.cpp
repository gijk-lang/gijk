#include "driver/process.hpp"

#include <cstdint>
#include <cstdio>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <share.h>
#include <sys/stat.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ; // POSIX asks programs to declare it
#endif

namespace gijk {

#ifdef _WIN32

namespace {
// Windows gives a program one line of text. This is how the C library there splits it into words again.
std::string quote(const std::string& word) {
    if (!word.empty() && word.find_first_of(" \t\"") == std::string::npos) return word;
    std::string out = "\"";
    std::size_t slashes = 0;
    for (const char c : word) {
        if (c == '"') out.append(slashes + 1, '\\');
        slashes = c == '\\' ? slashes + 1 : 0;
        out += c;
    }
    out.append(slashes, '\\');
    return out + '"';
}
} // namespace

int run_program(const std::vector<std::string>& words, bool quiet) {
    std::vector<std::string> safe;
    for (const std::string& w : words) safe.push_back(quote(w));
    std::vector<const char*> args;
    for (const std::string& w : safe) args.push_back(w.c_str());
    args.push_back(nullptr);
    std::fflush(stdout);
    std::fflush(stderr);
    int old_out = -1, old_err = -1, nothing = -1;
    if (quiet) {
        old_out = _dup(1);
        old_err = _dup(2);
        if (_sopen_s(&nothing, "NUL", _O_WRONLY, _SH_DENYNO, 0) == 0) {
            _dup2(nothing, 1);
            _dup2(nothing, 2);
            _close(nothing);
        }
    }
    const std::intptr_t code = _spawnvp(_P_WAIT, words[0].c_str(), args.data());
    if (quiet) {
        _dup2(old_out, 1);
        _dup2(old_err, 2);
        _close(old_out);
        _close(old_err);
    }
    return static_cast<int>(code);
}

#else

int run_program(const std::vector<std::string>& words, bool quiet) {
    std::vector<std::string> copy = words;
    std::vector<char*> args;
    for (std::string& w : copy) args.push_back(w.data());
    args.push_back(nullptr);
    std::fflush(stdout);
    std::fflush(stderr);
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) return kNotStarted;
    int failed = 0;
    if (quiet) {
        failed |= posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
        failed |= posix_spawn_file_actions_adddup2(&actions, 1, 2);
    }
    pid_t child = 0;
    if (failed == 0) failed = posix_spawnp(&child, args[0], &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (failed != 0) return kNotStarted;
    int status = 0;
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR) return kNotStarted;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

#endif

} // namespace gijk
