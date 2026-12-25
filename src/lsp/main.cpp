// gijk-lsp: talks to an editor over stdin and stdout.
#include "lsp/server.hpp"

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

std::optional<std::string> read_file(const std::string& path) {
    const std::filesystem::path file(std::u8string(path.begin(), path.end()));
    std::error_code error;
    if (std::filesystem::is_directory(file, error)) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (in.bad()) return std::nullopt;
    return text;
}

// A message comes after lines such as "Content-Length: 123\r\n" and an empty line. Empty at the end of the input.
std::optional<std::string> next_message() {
    constexpr std::size_t kMaxSize = std::size_t{1} << 30;
    std::size_t length = 0;
    while (true) {
        std::string line;
        int c = std::getchar();
        for (; c != EOF && c != '\n'; c = std::getchar())
            if (c != '\r' && line.size() < 1000) line += static_cast<char>(c);
        if (c == EOF) return std::nullopt;
        if (line.empty()) break;
        constexpr std::string_view name = "content-length:";
        bool same = line.size() > name.size();
        for (std::size_t i = 0; same && i < name.size(); ++i) same = (line[i] >= 'A' && line[i] <= 'Z' ? line[i] - 'A' + 'a' : line[i]) == name[i];
        if (!same) continue;
        length = 0;
        for (const char digit : line.substr(name.size()))
            if (digit >= '0' && digit <= '9' && length < kMaxSize) length = length * 10 + static_cast<std::size_t>(digit - '0');
    }
    if (length > kMaxSize) return std::nullopt;
    std::string out(length, '\0');
    if (std::fread(out.data(), 1, length, stdin) != length) return std::nullopt;
    return out;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> folders;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a.starts_with("-I") && a.size() > 2) {
            folders.emplace_back(a.substr(2));
        } else if (a != "--stdio") { // some editors add this one
            std::fputs("gijk-lsp is started by an editor, and shows it the mistakes in Gijk files.\nUsage: gijk-lsp [-Ifolder]\n", stderr);
            return a == "--help" ? 0 : 2;
        }
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    gijk::lsp::Server server(read_file, folders);
    while (!server.finished()) {
        const std::optional<std::string> message = next_message();
        if (!message) return 1;
        for (const std::string& answer : server.handle(*message)) std::printf("Content-Length: %zu\r\n\r\n%s", answer.size(), answer.c_str());
        std::fflush(stdout);
    }
    return *server.finished();
}
