// The gijk command. So far it can do one thing: gijk fmt.
#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "fmt/printer.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace gijk;

constexpr std::string_view kHelp = "Usage: gijk fmt [--check] [files or folders]\n"
                                   "\n"
                                   "Writes Gijk files in the standard layout. Without a name it takes every .gijk file\n"
                                   "in this folder and the folders in it.\n"
                                   "\n"
                                   "  --check   change nothing, only show the files that would change\n";

// Exit codes.
constexpr int kDone = 0;
constexpr int kFailed = 1; // a file has mistakes, or --check found something to change
constexpr int kWrongUse = 2;

struct Argument {
    std::string text;
    Span at; // in the command line, which is a source file too, so that errors can point at it
};

class Fmt {
public:
    Fmt(SourceManager& sources, DiagnosticEngine& diag, bool check) : sources_(sources), diag_(diag), check_(check) {}

    // A file, or a folder with files.
    void path(const Argument& arg) {
        std::error_code error;
        if (!fs::is_directory(arg.text, error)) return file(arg.text, arg.at);

        std::vector<fs::path> found;
        for (fs::recursive_directory_iterator it(arg.text, error), end; !error && it != end; it.increment(error)) {
            const std::string name = it->path().filename().string();
            std::error_code ignored;
            if (it->is_directory(ignored)) {
                if (name.starts_with('.')) it.disable_recursion_pending();
            } else if (it->path().extension() == ".gijk") {
                found.push_back(it->path());
            }
        }
        if (error) diag_.report(msg("E0904"), arg.at, {arg.text, error.message()});
        std::sort(found.begin(), found.end());
        for (const fs::path& p : found) file(p.lexically_normal(), arg.at);
    }

    int finish() const {
        std::fputs(diag_.render_terminal().c_str(), stderr);
        std::printf("%zu %s checked, %zu %s\n", files_, files_ == 1 ? "file" : "files", changed_, check_ ? "would change" : "changed");
        return diag_.has_errors() || (check_ && changed_ > 0) ? kFailed : kDone;
    }

private:
    void file(const fs::path& path, Span at) {
        const std::string name = path.generic_string();
        ++files_;
        std::error_code error;
        const auto size = fs::file_size(path, error);
        if (error) return void(diag_.report(msg("E0904"), at, {name, error.message()}));
        if (size > SourceManager::kMaxFileSize) return void(diag_.report(msg("E0906"), at, {name}));
        std::ifstream in(path, std::ios::binary);
        std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        if (!in) return void(diag_.report(msg("E0904"), at, {name, "the file cannot be opened"}));
        in.close(); // Windows does not replace a file that is still open

        const std::optional<FileId> id = sources_.add(name, std::move(text));
        if (!id) return void(diag_.report(msg("E0906"), at, {name}));
        const std::optional<std::string> result = format(sources_, *id, names_, diag_);
        if (!result || *result == sources_.file(*id).text()) return;
        if (!check_) {
            if (const std::string problem = write(path, *result); !problem.empty())
                return void(diag_.report(msg("E0905"), at, {name, problem}));
        }
        ++changed_;
        std::printf("%s %s\n", check_ ? "would change" : "changed", name.c_str());
    }

    // Writes a new file next to the old one and then swaps them, so that a full disk cannot destroy the old one.
    static std::string write(const fs::path& path, const std::string& text) {
        std::error_code error;
        const fs::path target = fs::canonical(path, error); // follows links
        if (error) return error.message();
        fs::path fresh = target;
        fresh += ".gijk-fmt-new";
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        std::string problem;
        if (!out) {
            problem = "the new text could not be saved";
        } else {
            fs::permissions(fresh, fs::status(target, error).permissions(), error);
            if (!error) fs::rename(fresh, target, error);
            if (error) problem = error.message();
        }
        if (!problem.empty()) fs::remove(fresh, error);
        return problem;
    }

    SourceManager& sources_;
    DiagnosticEngine& diag_;
    Interner names_;
    bool check_;
    std::size_t files_ = 0;
    std::size_t changed_ = 0;
};

int run(const std::vector<std::string>& words) {
    std::string line = "gijk";
    std::vector<Argument> args;
    for (const std::string& w : words) {
        const auto start = static_cast<std::uint32_t>(line.size() + 1);
        line += ' ' + w;
        args.push_back({w, {0, start, static_cast<std::uint32_t>(line.size())}});
    }
    SourceManager sources;
    DiagnosticEngine diag(sources);
    const std::optional<FileId> command_line = sources.add("command line", line);
    if (!command_line) return kWrongUse;

    const auto wants_help = [](const Argument& a) { return a.text == "--help" || a.text == "-h" || a.text == "help"; };
    if (args.empty() || std::any_of(args.begin(), args.end(), wants_help)) {
        std::fwrite(kHelp.data(), 1, kHelp.size(), stdout);
        return args.empty() ? kWrongUse : kDone;
    }

    bool check = false;
    std::vector<Argument> paths;
    if (args[0].text != "fmt") {
        diag.report(msg("E0902"), args[0].at, {args[0].text});
    } else {
        for (std::size_t i = 1; i < args.size(); ++i) {
            if (args[i].text == "--check") check = true;
            else if (args[i].text.starts_with('-')) diag.report(msg("E0903"), args[i].at, {args[i].text});
            else paths.push_back(args[i]);
        }
    }
    if (diag.has_errors()) {
        std::fputs(diag.render_terminal().c_str(), stderr);
        return kWrongUse;
    }

    if (paths.empty()) paths.push_back({".", args[0].at});
    Fmt fmt(sources, diag, check);
    for (const Argument& p : paths) fmt.path(p);
    return fmt.finish();
}

} // namespace

int main(int argc, char** argv) { return run(std::vector<std::string>(argv + std::min(argc, 1), argv + argc)); }
