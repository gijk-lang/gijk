#include "driver/process.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>

#ifdef _WIN32
#include <process.h>
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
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

int run_program_into(const std::vector<std::string>& words, const std::string& output) {
    std::string line;
    for (const std::string& w : words) line += (line.empty() ? "" : " ") + quote(w);
    SECURITY_ATTRIBUTES share{};
    share.nLength = sizeof share;
    share.bInheritHandle = TRUE;
    const HANDLE in = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &share, OPEN_EXISTING, 0, nullptr);
    const HANDLE out = CreateFileA(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &share, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    int result = kNotStarted;
    if (in != INVALID_HANDLE_VALUE && out != INVALID_HANDLE_VALUE) {
        STARTUPINFOA start{};
        start.cb = sizeof start;
        start.dwFlags = STARTF_USESTDHANDLES;
        start.hStdInput = in;
        start.hStdOutput = out;
        start.hStdError = out;
        PROCESS_INFORMATION child{};
        if (CreateProcessA(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &child)) {
            WaitForSingleObject(child.hProcess, INFINITE);
            DWORD code = 1;
            GetExitCodeProcess(child.hProcess, &code);
            CloseHandle(child.hThread);
            CloseHandle(child.hProcess);
            result = static_cast<int>(code);
        }
    }
    if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    return result;
}

int run_program(const std::vector<std::string>& words, bool quiet) {
    std::fflush(stdout);
    std::fflush(stderr);
    if (quiet) return run_program_into(words, "NUL");
    std::vector<std::string> safe;
    for (const std::string& w : words) safe.push_back(quote(w));
    std::vector<const char*> args;
    for (const std::string& w : safe) args.push_back(w.c_str());
    args.push_back(nullptr);
    return static_cast<int>(_spawnvp(_P_WAIT, words[0].c_str(), args.data()));
}

#else

namespace {
// `output` is null when the program reads and prints where gijk does.
int start_and_wait(const std::vector<std::string>& words, const char* output) {
    std::vector<std::string> copy = words;
    std::vector<char*> args;
    for (std::string& w : copy) args.push_back(w.data());
    args.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) return kNotStarted;
    int failed = 0;
    if (output != nullptr) {
        failed |= posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        failed |= posix_spawn_file_actions_addopen(&actions, 1, output, O_WRONLY | O_CREAT | O_TRUNC, 0600);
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
} // namespace

int run_program(const std::vector<std::string>& words, bool quiet) {
    std::fflush(stdout);
    std::fflush(stderr);
    return start_and_wait(words, quiet ? "/dev/null" : nullptr);
}

int run_program_into(const std::vector<std::string>& words, const std::string& output) { return start_and_wait(words, output.c_str()); }

#endif

void in_parallel(std::size_t count, const std::function<void(std::size_t)>& work) {
    std::atomic<std::size_t> next = 0;
    const auto take = [&] {
        for (std::size_t i = next++; i < count; i = next++) work(i);
    };
    std::vector<std::thread> others;
    const std::size_t threads = std::min<std::size_t>(count, std::max(1U, std::thread::hardware_concurrency()));
    for (std::size_t i = 1; i < threads; ++i) others.emplace_back(take);
    take();
    for (std::thread& t : others) t.join();
}

} // namespace gijk
