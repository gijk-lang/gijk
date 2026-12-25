#include "verify/fix.hpp"

#include "core/diag.hpp"
#include "sema/checker.hpp"
#include "verify/check_program.hpp"

#include <algorithm>
#include <array>
#include <set>

namespace gijk::verify {
namespace {

// The errors whose suggestion is one of the changes in fix.hpp. Others also know better code, such as a missing `pub`,
// but whether that is what the programmer wants is for the programmer to say.
constexpr std::array<std::string_view, 11> kFixable{
    "E0213", "E0310", "E0312", "E0314", // .copy()
    "E0243",                            // var
    "E0247",                            // inout
    "E0302",                            // .copy(), from, the region
    "E0303", "E0304",                   // .copy()
    "E0340", "E0341",                   // a line of an `extern` block, as the C header says it
};

bool fixable(const Diagnostic& d, FileId file) {
    if (std::find(kFixable.begin(), kFixable.end(), d.info().code) == kFixable.end() || d.other_choices()) return false;
    const auto here = [&](const FixIt& f) { return f.span.file == file; };
    const auto changes = [](const FixIt& f) { return !f.replacement.empty() || f.span.start != f.span.end; };
    return std::all_of(d.fixes().begin(), d.fixes().end(), here) && std::any_of(d.fixes().begin(), d.fixes().end(), changes);
}

bool touch(const FixIt& a, const FixIt& b) { return a.span.start <= b.span.end && b.span.start <= a.span.end; }

} // namespace

std::optional<std::string> fix(const std::string& path, std::string text, const FileReader& read, const HeaderReader& read_header) {
    // One change can uncover another mistake, so this takes several rounds. A text that was there before means that two
    // changes undo each other.
    for (std::set<std::string> seen; seen.insert(text).second;) {
        SourceManager sources;
        DiagnosticEngine diag(sources);
        Interner names;
        const std::optional<FileId> file = sources.add(path, text);
        if (!file) return std::nullopt;
        Program program = analyze(sources, *file, names, diag, read, false, read_header);
        if (!diag.has_errors()) check_program(program, sources, names, diag);
        if (!diag.has_errors()) return text;

        std::vector<FixIt> all;
        for (const Diagnostic& d : diag.all()) {
            if (!fixable(d, *file)) continue;
            const auto taken = [&](const FixIt& f) { return std::any_of(all.begin(), all.end(), [&](const FixIt& g) { return touch(f, g); }); };
            if (std::none_of(d.fixes().begin(), d.fixes().end(), taken)) all.insert(all.end(), d.fixes().begin(), d.fixes().end());
        }
        const std::optional<std::string> next = apply_fixes(text, all);
        if (!next) return std::nullopt;
        text = *next;
    }
    return std::nullopt;
}

} // namespace gijk::verify
