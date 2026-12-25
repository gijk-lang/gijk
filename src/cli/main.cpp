// The gijk command.
#include "cimport/read_header.hpp"
#include "codegen/c23_emitter.hpp"
#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "driver/c_compiler.hpp"
#include "driver/install_help.hpp"
#include "fmt/printer.hpp"
#include "hir/hir.hpp"
#include "sema/checker.hpp"
#include "sema/describe.hpp"
#include "sema/root.hpp"
#include "verify/check_program.hpp"
#include "verify/fix.hpp"
#include "verify/hir_sanity.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

namespace fs = std::filesystem;
using namespace gijk;

constexpr std::string_view kHelp =
    "Usage: gijk <command> [options] [files]\n"
    "\n"
    "  gijk run [options] file.gijk [words]    run a program; it gets the words with process.args()\n"
    "  gijk build [options] file.gijk          make a program that runs without gijk\n"
    "  gijk test [options] [folders or names]  run every function with @test, also in the folders in this one\n"
    "  gijk check [--json] file.gijk           look for mistakes in a program, without running it\n"
    "  gijk audit file.gijk                    list the code that gijk cannot check: @trusted functions and C headers\n"
    "  gijk fix file.gijk                      make the changes that `gijk check` is sure about\n"
    "  gijk fmt [--check] [files or folders]   write files in the standard layout\n"
    "\n"
    "Options of gijk build, gijk run and gijk test:\n"
    "  -o name                                 the name of the program (only build)\n"
    "  --lib                                   make a library for C: the functions with @export_c (only build)\n"
    "  --emit-c                                write the C code and stop (only build)\n"
    "  -O0 -O1 -O2 -O3                         how much to optimize; build uses -O2 and run uses -O1\n"
    "  --sanitize                              also stop on mistakes in memory use\n"
    "  --cc=name                               the C compiler to use, otherwise clang, gcc or cc\n"
    "  -lname -Lfolder                         a C library that the program uses, and where it is\n"
    "  -Ifolder                                where the headers of @c_import are (also for check, fix and audit)\n"
    "\n"
    "gijk --version shows which one this is.\n"
    "gijk check --json shows the mistakes in a form for editors and other tools.\n"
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

// Writes a new file next to the old one and then swaps them, so that a full disk cannot destroy the old one.
std::string replace_file(const fs::path& path, const std::string& text) {
    std::error_code error;
    const fs::path target = fs::canonical(path, error); // follows links
    if (error) return error.message();
    fs::path fresh = target;
    fresh += ".gijk-new";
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

// Every .gijk file in a folder and the folders in it, in order. Folders such as .git are left alone.
std::vector<fs::path> gijk_files(const std::string& folder, std::error_code& error) {
    std::vector<fs::path> found;
    for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        std::error_code ignored;
        if (it->is_directory(ignored)) {
            if (it->path().filename().string().starts_with('.')) it.disable_recursion_pending();
        } else if (it->path().extension() == ".gijk") {
            found.push_back(it->path());
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

class Fmt {
public:
    Fmt(SourceManager& sources, DiagnosticEngine& diag, bool check) : sources_(sources), diag_(diag), check_(check) {}

    // A file, or a folder with files.
    void path(const Argument& arg) {
        std::error_code error;
        if (!fs::is_directory(arg.text, error)) return file(arg.text, arg.at);

        const std::vector<fs::path> found = gijk_files(arg.text, error);
        if (error) diag_.report(msg("E0904"), arg.at, {arg.text, error.message()});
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
            if (const std::string problem = replace_file(path, *result); !problem.empty())
                return void(diag_.report(msg("E0905"), at, {name, problem}));
        }
        ++changed_;
        std::printf("%s %s\n", check_ ? "would change" : "changed", name.c_str());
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
        if (args_[0].text == "--version" || args_[0].text == "version") {
            std::printf("gijk %s\n", GIJK_VERSION);
            return kDone;
        }
        if (args_[0].text == "fmt") return format_files();
        if (args_[0].text == "check") return check();
        if (args_[0].text == "fix") return fix();
        if (args_[0].text == "audit") return audit();
        if (args_[0].text == "build") return build(false);
        if (args_[0].text == "run") return build(true);
        if (args_[0].text == "test") return test();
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
        bool dump = false, json = false;
        const auto show = [&](int code) {
            if (!json) return this->show(code);
            const std::string all = diag_.render_json();
            std::fwrite(all.data(), 1, all.size(), stdout);
            return code;
        };
        std::optional<Argument> path;
        for (std::size_t i = 1; i < args_.size(); ++i) {
            if (folder_option(i)) continue;
            if (args_[i].text == "--dump-hir") dump = true;
            else if (args_[i].text == "--json") json = true;
            else if (args_[i].text.starts_with('-')) unknown_option(args_[i]);
            else if (path) diag_.report(msg("E0907"), args_[i].at, {"check"});
            else path = args_[i];
        }
        if (!path && !diag_.has_errors()) diag_.report(msg("E0907"), args_[0].at, {"check"});
        if (diag_.has_errors()) return show(kWrongUse);
        Program program;
        std::vector<hir::Function> functions;
        const bool fine = compile(*path, false, program, functions);
        if (dump && !json)
            for (const hir::Function& f : functions)
                if (!program.modules[program.functions[f.decl].module].is_std && program.functions[f.decl].header == kNoIndex)
                    std::printf("%s\n", hir::dump(program, names_, f).c_str());
        return show(fine ? kDone : kFailed);
    }

    int fix() {
        std::optional<Argument> path;
        for (std::size_t i = 1; i < args_.size(); ++i) {
            if (folder_option(i)) continue;
            if (args_[i].text.starts_with('-')) unknown_option(args_[i]);
            else if (path) diag_.report(msg("E0907"), args_[i].at, {"fix"});
            else path = args_[i];
        }
        if (!path && !diag_.has_errors()) diag_.report(msg("E0907"), args_[0].at, {"fix"});
        if (diag_.has_errors()) return show(kWrongUse);
        Program program;
        std::vector<hir::Function> functions;
        if (compile(*path, false, program, functions)) {
            std::printf("%s has nothing to fix\n", path->text.c_str());
            return show(kDone); // warnings
        }
        const std::optional<std::string> old = read_file(path->text);
        if (!old) return show(kFailed);
        const std::optional<std::string> fixed = verify::fix(path->text, *old, read_file, header_reader());
        if (!fixed) {
            diag_.report(msg("E0912"), path->at, {path->text});
            return show(kFailed);
        }
        if (const std::string problem = replace_file(path->text, *fixed); !problem.empty()) {
            DiagnosticEngine only(sources_);
            only.report(msg("E0905"), path->at, {path->text, problem});
            std::fputs(only.render_terminal().c_str(), stderr);
            return kFailed;
        }
        // No change adds or removes a line.
        const SourceFile before(path->text, *old), after(path->text, *fixed);
        for (std::uint32_t line = 1; line <= before.line_count(); ++line) {
            const std::string was(before.line_text(line)), is(after.line_text(line));
            if (was != is) std::printf("%s:%u\n- %s\n+ %s\n", path->text.c_str(), line, was.c_str(), is.c_str());
        }
        return kDone;
    }

    // What a person must check: every @trusted function with its reason, and what the C headers offer.
    int audit() {
        std::optional<Argument> path;
        for (std::size_t i = 1; i < args_.size(); ++i) {
            if (folder_option(i)) continue;
            if (args_[i].text.starts_with('-')) unknown_option(args_[i]);
            else if (path) diag_.report(msg("E0907"), args_[i].at, {"audit"});
            else path = args_[i];
        }
        if (!path && !diag_.has_errors()) diag_.report(msg("E0907"), args_[0].at, {"audit"});
        if (diag_.has_errors()) return show(kWrongUse);
        Program program;
        std::vector<hir::Function> functions;
        if (!compile(*path, false, program, functions)) return show(kFailed);
        show(kDone); // warnings

        std::size_t trusted = 0, silent = 0;
        for (const hir::Function& h : functions) {
            const FnDecl& f = program.functions[h.decl];
            const Module& m = program.modules[f.module];
            if (!f.trusted) continue;
            ++trusted;
            const Span at = m.ast.span(signature_of(m.ast, f.node));
            const SourceFile& file = sources_.file(at.file);
            std::printf("%s:%u: %s\n", std::string(file.name()).c_str(), file.line_of(at.start), std::string(names_.text(f.name)).c_str());
            const std::vector<std::string> why = comment_above(m, file, m.ast.span(f.node).start);
            if (why.empty()) ++silent;
            if (why.empty()) std::printf("    NO REASON: write a comment above it that says why it is safe\n");
            for (const std::string& line : why) std::printf("    %s\n", line.c_str());
            std::set<std::string> calls;
            for (const hir::Expr& e : h.exprs)
                if (e.op == hir::Op::Call && program.functions[e.index].header != kNoIndex) calls.emplace(names_.text(program.functions[e.index].name));
            std::string all;
            for (const std::string& c : calls) all += (all.empty() ? "" : ", ") + c;
            if (!all.empty()) std::printf("    calls C: %s\n", all.c_str());
        }
        std::printf("%s%zu trusted %s, %zu without a reason\n", trusted == 0 ? "" : "\n", trusted, trusted == 1 ? "function" : "functions", silent);
        for (const CImport& h : program.headers) {
            std::size_t fine = 0;
            for (const auto& [name, f] : h.info.functions) fine += f.problem.empty() ? 1 : 0;
            std::printf("\n%s (%s): Gijk can use %zu functions, %zu structs and %zu constants\n", h.name.c_str(), h.info.file.c_str(), fine, h.info.structs.size(), h.info.constants.size());
            std::map<std::string, std::string> reasons; // reason -> names
            for (const CHeader::Skipped& s : h.info.skipped) reasons[s.why] += (reasons[s.why].empty() ? "" : ", ") + s.name;
            for (const auto& [why, all] : reasons) std::printf("    left out, because %s: %s\n", why.c_str(), all.c_str());
        }
        return silent == 0 ? kDone : kFailed;
    }

    // -Ifolder or -I folder
    bool folder_option(std::size_t& i) {
        const std::string& a = args_[i].text;
        if (!a.starts_with("-I")) return false;
        if (a.size() > 2) folders_.push_back(a.substr(2));
        else if (i + 1 == args_.size()) diag_.report(msg("E0910"), args_[i].at, {a});
        else folders_.push_back(args_[++i].text);
        return true;
    }
    HeaderReader header_reader() const {
        return [this](const std::string& name, const std::string& folder) { return read_header(name, folder, folders_); };
    }

    // Everything up to the program in small steps. False when there are errors.
    bool compile(const Argument& path, bool needs_main, Program& program, std::vector<hir::Function>& functions) {
        const std::optional<FileId> file = load(path);
        if (!file) return false;
        program = analyze(sources_, *file, names_, diag_, read_file, needs_main, header_reader());
        if (diag_.has_errors()) return false;
        functions = verify::check_program(program, sources_, names_, diag_);
        return !diag_.has_errors();
    }

    // The options that build, run and test share.
    bool compile_option(std::size_t& i, CompileOptions& options) {
        const std::string& a = args_[i].text;
        if (folder_option(i)) return true;
        if (a.starts_with("-l") || a.starts_with("-L")) {
            if (a.size() > 2) options.link.push_back(a);
            else if (i + 1 == args_.size()) diag_.report(msg("E0910"), args_[i].at, {a});
            else options.link.push_back(a + args_[++i].text);
            return true;
        }
        if (a == "-O0" || a == "-O1" || a == "-O2" || a == "-O3") options.optimize = a;
        else if (a == "--sanitize") options.sanitize = true;
        else if (a.starts_with("--cc=") && a.size() > 5) options.compiler = a.substr(5);
        else return false;
        return true;
    }
    // Where to look for headers, and what C code with them needs.
    void add_headers(const Program& program, CompileOptions& options) const {
        options.folders = folders_;
        options.imports_c = !program.headers.empty();
        for (const CImport& h : program.headers) options.folders.push_back(h.folder.empty() ? "." : h.folder);
    }

    // One file with tests. Each has its own sources and messages, because it is a program of its own.
    struct TestFile {
        TestFile(std::string file_name, std::string file_top) : name(std::move(file_name)), top(std::move(file_top)), diag(sources) {}
        std::string name, top;
        SourceManager sources;
        DiagnosticEngine diag;
        Interner names;
        Program program;
        std::vector<std::uint32_t> tests; // functions
        std::string code;
        CompileOptions options;
        std::optional<TempFolder> folder;
        CompileResult result = CompileResult::Failed;
        std::string used;
        bool broken = false;
        std::string program_file() const {
            fs::path file = folder->path() / "program";
#ifdef _WIN32
            file += ".exe";
#endif
            return file.string();
        }
        std::string output(std::size_t test) const { return (folder->path() / ("output" + std::to_string(test))).string(); }
    };

    // Everything up to the C code. Leaves `tests` empty when the file has none that fit.
    void prepare(TestFile& t, const std::vector<std::string>& wanted, const CompileOptions& options) {
        const auto fits = [&](std::string_view name) {
            return wanted.empty() || std::any_of(wanted.begin(), wanted.end(), [&](const std::string& w) { return name.find(w) != std::string_view::npos; });
        };
        std::optional<std::string> text = read_file(t.name);
        if (!text || text->find("@test") == std::string::npos || !fits(*text)) return; // most files
        const std::string root = find_root(t.name, *text, t.top, read_file);
        const std::optional<FileId> file = t.sources.add(t.name, std::move(*text));
        if (!file) return;
        t.program = analyze(t.sources, *file, t.names, t.diag, read_file, false, header_reader(), root);
        std::vector<hir::Function> functions;
        if (!t.diag.has_errors()) functions = verify::check_program(t.program, t.sources, t.names, t.diag);
        std::fputs(t.diag.render_terminal().c_str(), stderr);
        t.broken = t.diag.has_errors();
        if (t.broken) return;
        for (std::uint32_t f = 0; f < t.program.functions.size(); ++f)
            if (const FnDecl& d = t.program.functions[f]; d.test && d.module == 0 && fits(t.names.text(d.name))) t.tests.push_back(f);
        if (t.tests.empty()) return;
        t.code = emit_tests(t.program, t.sources, t.names, functions, t.tests);
        t.options = options;
        add_headers(t.program, t.options);
    }

    // `gijk test`: a file, a folder, or a part of the names of tests.
    int test() {
        CompileOptions options;
        options.optimize = "-O1";
        std::vector<std::unique_ptr<TestFile>> files;
        std::vector<std::string> wanted;
        std::set<std::string> seen;
        std::string places;
        const auto add = [&](const std::string& path, bool folder) {
            std::error_code error;
            const bool inside = fs::path(path).is_relative() && !path.starts_with("..");
            std::string top = inside ? "" : folder ? fs::path(path).lexically_normal().generic_string() : folder_of(fs::path(path).generic_string());
            if (!top.empty() && !top.ends_with('/')) top += '/';
            for (const fs::path& p : folder ? gijk_files(path, error) : std::vector<fs::path>{path}) {
                const std::string name = p.lexically_normal().generic_string();
                if (seen.insert(name).second) files.push_back(std::make_unique<TestFile>(name, top));
            }
            places += (places.empty() ? "`" : ", `") + path + '`';
            return error;
        };
        for (std::size_t i = 1; i < args_.size(); ++i) {
            const std::string& a = args_[i].text;
            std::error_code error;
            if (compile_option(i, options)) continue;
            if (a.starts_with('-')) unknown_option(args_[i]);
            else if (fs::is_directory(a, error)) error = add(a, true);
            else if (fs::exists(a, error)) error = add(a, false);
            else if (a.ends_with(".gijk") || a.find_first_of("/\\") != std::string::npos) diag_.report(msg("E0904"), args_[i].at, {a, "the file cannot be opened"});
            else wanted.push_back(a);
            if (error) diag_.report(msg("E0904"), args_[i].at, {a, error.message()});
        }
        if (diag_.has_errors()) return show(kWrongUse);
        if (places.empty()) add(".", true);

        for (const auto& t : files) prepare(*t, wanted, options);
        std::vector<TestFile*> ready;
        std::size_t broken = 0;
        for (const auto& t : files) {
            broken += t->broken ? 1 : 0;
            if (!t->tests.empty()) ready.push_back(t.get());
        }
        for (TestFile* t : ready) {
            std::optional<TempFolder> folder = temp_folder(args_[0].at);
            if (!folder) return show(kFailed);
            t->folder.emplace(std::move(*folder));
        }
        in_parallel(ready.size(), [&](std::size_t i) { ready[i]->result = compile_c(*ready[i]->folder, ready[i]->code, ready[i]->program_file(), ready[i]->options, ready[i]->used); });
        for (const TestFile* t : ready)
            if (!compiled(t->result, t->used, args_[0].at, t->options.imports_c)) return show(kFailed);

        struct Run {
            TestFile* file;
            std::size_t test;
            int code = kNotStarted;
        };
        std::vector<Run> runs;
        for (TestFile* t : ready)
            for (std::size_t i = 0; i < t->tests.size(); ++i) runs.push_back({t, i});
        in_parallel(runs.size(), [&](std::size_t i) { runs[i].code = run_program_into({runs[i].file->program_file(), std::to_string(runs[i].test)}, runs[i].file->output(runs[i].test)); });

        std::size_t failed = 0;
        for (auto first = runs.begin(); first != runs.end();) {
            const auto end = std::find_if(first, runs.end(), [&](const Run& r) { return r.file != first->file; });
            const auto bad = static_cast<std::size_t>(std::count_if(first, end, [](const Run& r) { return r.code != 0; }));
            const auto all = static_cast<std::size_t>(end - first);
            failed += bad;
            if (bad == 0) std::printf("%s: %zu passed\n", first->file->name.c_str(), all);
            else std::printf("%s: %zu of %zu passed\n", first->file->name.c_str(), all - bad, all);
            for (; first != end; ++first)
                if (first->code != 0) show_failed(*first->file, first->test, first->code);
        }
        if (runs.empty() && broken == 0) {
            std::string what = places == "`.`" ? "this folder" : places;
            for (const std::string& w : wanted) what += (&w == &wanted[0] ? " with the name `" : " or `") + w + '`';
            diag_.report(msg("E0916"), args_.back().at, {what});
            return show(kFailed);
        }
        std::printf("%s%zu passed, %zu failed", runs.empty() ? "" : "\n", runs.size() - failed, failed);
        if (broken > 0) std::printf(", %zu %s", broken, broken == 1 ? "file has mistakes" : "files have mistakes");
        std::printf("\n");
        return failed == 0 && broken == 0 ? kDone : kFailed;
    }

    static void show_failed(const TestFile& t, std::size_t test, int code) {
        constexpr std::size_t kMost = 10000;
        const FnDecl& f = t.program.functions[t.tests[test]];
        std::printf("  FAILED %s\n", std::string(t.names.text(f.name)).c_str());
        std::string output = read_file(t.output(test)).value_or("");
        for (std::size_t at = 0; (at = output.find("\r\n", at)) != std::string::npos;) output.erase(at, 1); // stderr on Windows
        if (output.size() > kMost) {
            const std::size_t line = output.find('\n', output.size() - kMost);
            output = "... (only the end is shown)\n" + output.substr(line == std::string::npos ? output.size() - kMost : line + 1);
        }
        for (std::size_t at = 0; at < output.size();) {
            const std::size_t end = std::min(output.find('\n', at), output.size());
            std::printf("    %s\n", output.substr(at, end - at).c_str());
            at = end + 1;
        }
        if (code == kNotStarted) std::printf("    the test could not be started\n");
        else if (output.empty()) std::printf("    the test ended with the code %d and said nothing\n", code);
    }

    // `gijk build` and `gijk run`.
    int build(bool run) {
        CompileOptions options;
        options.optimize = run ? "-O1" : "-O2";
        std::string out;
        std::optional<Argument> path;
        std::vector<std::string> words;
        bool only_c = false, library = false;
        const std::string command = args_[0].text;
        for (std::size_t i = 1; i < args_.size(); ++i) {
            const std::string& a = args_[i].text;
            if (run && path) { // the rest is for the program
                words.push_back(a);
                continue;
            }
            if (compile_option(i, options)) continue;
            if (a == "--emit-c" && !run) only_c = true;
            else if (a == "--lib" && !run) library = true;
            else if (a == "-o" && !run) {
                if (i + 1 == args_.size()) diag_.report(msg("E0910"), args_[i].at, {a});
                else out = args_[++i].text;
            } else if (a.starts_with('-')) unknown_option(args_[i]);
            else if (path) diag_.report(msg("E0907"), args_[i].at, {command});
            else path = args_[i];
        }
        if (!path && !diag_.has_errors()) diag_.report(msg("E0907"), args_[0].at, {command});
        if (diag_.has_errors()) return show(kWrongUse);

        Program program;
        std::vector<hir::Function> functions;
        if (!compile(*path, !library, program, functions)) return show(kFailed);
        if (library && std::none_of(program.functions.begin(), program.functions.end(), [](const FnDecl& f) { return f.export_c; })) {
            diag_.report(msg("E0913"), path->at, {path->text});
            return show(kFailed);
        }
        if (const std::string wrong = verify::hir_sanity(program, sources_, names_, functions); !wrong.empty()) {
            diag_.report(msg("E0911"), path->at, {wrong});
            return show(kFailed);
        }
        show(kDone); // warnings
        add_headers(program, options);
        if (out.empty()) out = fs::path(path->text).stem().string();
        if (library) return build_library(program, functions, *path, out, options, only_c);
        const std::string code = emit_c(program, sources_, names_, functions);

        if (only_c) {
            const fs::path file = out.ends_with(".c") ? out : out + ".c";
            return write_made({{file, code}, {file.parent_path() / "gijk_rt.h", runtime_header()}}, path->at) ? kDone : show(kFailed);
        }

        const std::optional<TempFolder> folder = temp_folder(path->at);
        if (!folder) return show(kFailed);
        fs::path program_file = run ? folder->path() / "program" : fs::path(out);
#ifdef _WIN32
        if (program_file.extension() != ".exe") program_file += ".exe";
#endif
        std::string used;
        if (!compiled(compile_c(*folder, code, program_file, options, used), used, path->at, options.imports_c)) return show(kFailed);
        if (!run) return kDone;
        words.insert(words.begin(), program_file.string());
        return run_program(words);
    }

    // `gijk build --lib`: `out` is a folder and a name, such as "build/shop".
    int build_library(Program& program, const std::vector<hir::Function>& functions, const Argument& path, const std::string& out,
                      const CompileOptions& options, bool only_c) {
        const fs::path folder = fs::path(out).parent_path();
        const std::string name = fs::path(out).filename().string();
        const Library code = emit_library(program, sources_, names_, functions, name);
        if (!write_made({{folder / (name + ".h"), code.header}, {folder / (name + ".c"), code.code}, {folder / "gijk_rt.h", runtime_header()}}, path.at))
            return show(kFailed);
        std::vector<std::string> made;
        if (!only_c) {
            const std::optional<TempFolder> scratch = temp_folder(path.at);
            if (!scratch) return show(kFailed);
            std::string used;
            if (!compiled(compile_library(*scratch, folder, name, options, used, made), used, path.at, options.imports_c)) return show(kFailed);
        }
        std::string all = name + ".h, " + name + ".c, gijk_rt.h";
        for (const std::string& file : made) all += ", " + file;
        std::printf("made %s\n", all.c_str());
        return kDone;
    }

    // Writes files that only gijk makes. A file with the same name that somebody wrote by hand stays as it is.
    bool write_made(const std::vector<std::pair<fs::path, std::string_view>>& files, Span at) {
        for (const auto& [path, text] : files) {
            std::error_code error;
            if (!fs::exists(path, error)) continue;
            const std::optional<std::string> old = read_file(path.string());
            const auto first_words = [](std::string_view s) { return s.substr(0, std::min<std::size_t>(s.size(), 16)); };
            if (old && (old->empty() || first_words(*old) == first_words(text))) continue;
            diag_.report(msg("E0915"), at, {path.generic_string()});
            return false;
        }
        for (const auto& [path, text] : files) {
            if (write_file(path, text)) continue;
            diag_.report(msg("E0905"), at, {path.generic_string(), "the file cannot be opened"});
            return false;
        }
        return true;
    }

    std::optional<TempFolder> temp_folder(Span at) {
        std::optional<TempFolder> folder = TempFolder::make();
        if (!folder) diag_.report(msg("E0905"), at, {"the folder for temporary files", "no new folder can be made there"});
        return folder;
    }

    bool compiled(CompileResult result, const std::string& used, Span at, bool imports_c) {
        switch (result) {
        case CompileResult::Done: return true;
        case CompileResult::NoCompiler: diag_.report(msg("E0908"), args_[0].at, {used, how_to_install(Missing::Compiler)}); break;
        case CompileResult::OldCompiler: diag_.report(msg("E0908", "old"), args_[0].at, {used, how_to_install(Missing::Compiler)}); break;
        case CompileResult::NoLibrary: diag_.report(msg("E0908", "library"), args_[0].at, {used, how_to_install(Missing::Library)}); break;
        case CompileResult::NoArchiver: diag_.report(msg("E0914"), args_[0].at, {used}); break;
        case CompileResult::Failed: diag_.report(imports_c ? msg("E0909", "library") : msg("E0909"), at, {used}); break;
        }
        return false;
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
    std::vector<std::string> folders_; // -I
    bool fine_ = false;
};

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8); // messages show code and names in every language
#endif
    return Command(std::vector<std::string>(argv + std::min(argc, 1), argv + argc)).run();
}
