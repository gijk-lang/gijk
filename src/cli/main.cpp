// The gijk command.
#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "fmt/printer.hpp"
#include "hir/hir.hpp"
#include "sema/checker.hpp"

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

constexpr std::string_view kHelp =
    "Usage: gijk <command> [options] [files]\n"
    "\n"
    "  gijk check file.gijk                    look for mistakes in a program, without running it\n"
    "  gijk fmt [--check] [files or folders]   write files in the standard layout\n"
    "\n"
    "gijk check --dump-hir also shows the program in small steps, with every move, copy, drop and check.\n"
    "gijk fmt takes every .gijk file in this folder and the folders in it when no name is given.\n"
    "With --check it changes nothing, and only shows the files that would change.\n";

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

std::optional<std::string> read_file(const std::string& path) {
    std::error_code error;
    if (fs::is_directory(path, error)) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (in.bad()) return std::nullopt;
    return text;
}

class Command {
public:
    explicit Command(const std::vector<std::string>& words) : diag_(sources_) {
        std::string line = "gijk";
        for (const std::string& w : words) {
            const auto start = static_cast<std::uint32_t>(line.size() + 1);
            line += ' ' + w;
            args_.push_back({w, {0, start, static_cast<std::uint32_t>(line.size())}});
        }
        fine_ = sources_.add("command line", line).has_value();
    }

    int run() {
        if (!fine_) return kWrongUse;
        const auto wants_help = [](const Argument& a) { return a.text == "--help" || a.text == "-h" || a.text == "help"; };
        if (args_.empty() || std::any_of(args_.begin(), args_.end(), wants_help)) {
            std::fwrite(kHelp.data(), 1, kHelp.size(), stdout);
            return args_.empty() ? kWrongUse : kDone;
        }
        if (args_[0].text == "fmt") return format_files();
        if (args_[0].text == "check") return check();
        diag_.report(msg("E0902"), args_[0].at, {args_[0].text});
        return show(kWrongUse);
    }

private:
    int show(int code) const {
        std::fputs(diag_.render_terminal().c_str(), stderr);
        return code;
    }

    int format_files() {
        bool check = false;
        std::vector<Argument> paths;
        for (std::size_t i = 1; i < args_.size(); ++i) {
            if (args_[i].text == "--check") check = true;
            else if (args_[i].text.starts_with('-')) unknown_option(args_[i]);
            else paths.push_back(args_[i]);
        }
        if (diag_.has_errors()) return show(kWrongUse);
        if (paths.empty()) paths.push_back({".", args_[0].at});
        Fmt fmt(sources_, diag_, check);
        for (const Argument& p : paths) fmt.path(p);
        return fmt.finish();
    }

    int check() {
        bool dump = false;
        std::optional<Argument> path;
        for (std::size_t i = 1; i < args_.size(); ++i) {
            if (args_[i].text == "--dump-hir") dump = true;
            else if (args_[i].text.starts_with('-')) unknown_option(args_[i]);
            else if (path) diag_.report(msg("E0907"), args_[i].at, {"check"});
            else path = args_[i];
        }
        if (!path && !diag_.has_errors()) diag_.report(msg("E0907"), args_[0].at, {"check"});
        if (diag_.has_errors()) return show(kWrongUse);
        const std::optional<FileId> file = load(*path);
        if (!file) return show(kFailed);
        Program program = analyze(sources_, *file, names_, diag_, read_file, false);
        if (diag_.has_errors()) return show(kFailed);
        std::vector<hir::Function> functions = hir::lower(program, sources_, names_);
        hir::check_moves(program, names_, functions, diag_);
        if (dump)
            for (const hir::Function& f : functions)
                if (!program.modules[program.functions[f.decl].module].is_std)
                    std::printf("%s\n", hir::dump(program, names_, f).c_str());
        return show(diag_.has_errors() ? kFailed : kDone);
    }

    void unknown_option(const Argument& a) { diag_.report(msg("E0903"), a.at, {a.text, args_[0].text}); }

    std::optional<FileId> load(const Argument& path) {
        std::optional<std::string> text = read_file(path.text);
        if (!text) {
            diag_.report(msg("E0904"), path.at, {path.text, "the file cannot be opened"});
            return std::nullopt;
        }
        const std::optional<FileId> file = sources_.add(path.text, std::move(*text));
        if (!file) diag_.report(msg("E0906"), path.at, {path.text});
        return file;
    }

    SourceManager sources_;
    DiagnosticEngine diag_;
    Interner names_;
    std::vector<Argument> args_;
    bool fine_ = false;
};

} // namespace

int main(int argc, char** argv) {
    return Command(std::vector<std::string>(argv + std::min(argc, 1), argv + argc)).run();
}
