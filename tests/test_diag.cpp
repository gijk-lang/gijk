#include "core/diag.hpp"

#include "check.hpp"

using namespace gijk;

namespace {

// Messages for these tests only. They are not part of the compiler.
constexpr CodeInfo kError{"E0999", Stage::FirstDay, "title $0", "main", {"first", "second", "third"}, "do $0"};
constexpr CodeInfo kWarning{"W0999", Stage::FirstDay, "careful", "here", {}, "write it like this: `$F`"};

// The span of the `nth` place where `part` appears.
Span find(const SourceManager& sources, FileId file, std::string_view part, int nth = 1) {
    std::size_t at = sources.file(file).text().find(part);
    while (--nth > 0) at = sources.file(file).text().find(part, at + 1);
    CHECK(at != std::string_view::npos);
    const auto start = static_cast<std::uint32_t>(at);
    return {file, start, start + static_cast<std::uint32_t>(part.size())};
}

bool contains(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

void e0302_matches_the_plan() {
    SourceManager sources;
    const FileId file = *sources.add("src/main.gijk", check::read("sources/e0302.gijk"));
    DiagnosticEngine diag(sources);
    const Span call = find(sources, file, "names, s)");
    const Span value{file, call.end - 2, call.end - 1};
    const Span using_r = find(sources, file, "using r");
    diag.report(msg("E0302"), value, {"s", "names", "outer", "r", "format(\"user {7}\") using outer"})
        .note(0, find(sources, file, "outer"))
        .note(1, {file, find(sources, file, "region r").end - 1, find(sources, file, "region r").end})
        .fix({file, using_r.end - 1, using_r.end}, "outer");
    CHECK_SAME(diag.render_terminal(), check::read("golden/e0302.txt"));
    CHECK_SAME(diag.render_json(), check::read("golden/e0302.json"));
    CHECK(diag.has_errors());

    // The suggested edit gives the line that the help text promises.
    const auto fixed = apply_fixes(sources.file(file).text(), diag.all().front().fixes());
    CHECK(fixed && contains(*fixed, "let s = format(\"user {7}\") using outer\n"));
}

void two_spans_on_one_line() {
    SourceManager sources;
    const FileId file = *sources.add("a.gijk", "swap(inout a, inout b)\n");
    DiagnosticEngine diag(sources);
    diag.report(kError, find(sources, file, "inout b"), {"x"}).note(0, find(sources, file, "inout a"));
    CHECK_SAME(diag.render_terminal(), "error[E0999]: title x\n"
                                       "  --> a.gijk:1:15\n"
                                       "   |\n"
                                       " 1 | swap(inout a, inout b)\n"
                                       "   |      -------  ^^^^^^^ main\n"
                                       "   |      |\n"
                                       "   |      note: first\n"
                                       "   = help: do x\n");
}

void overlapping_and_equal_spans() {
    SourceManager sources;
    const FileId file = *sources.add("a.gijk", "one two three\n");
    DiagnosticEngine diag(sources);
    // The main mark lies inside the first note, and the second note starts with it.
    diag.report(kError, find(sources, file, "two"), {"x"})
        .note(0, {file, 0, 13})
        .note(1, find(sources, file, "two"));
    CHECK_SAME(diag.render_terminal(), "error[E0999]: title x\n"
                                       "  --> a.gijk:1:5\n"
                                       "   |\n"
                                       " 1 | one two three\n"
                                       "   | ----^^^------\n"
                                       "   | |   |\n"
                                       "   | |   note: second\n"
                                       "   | |   |\n"
                                       "   | |   main\n"
                                       "   | |\n"
                                       "   | note: first\n"
                                       "   = help: do x\n");
}

void utf8_columns() {
    SourceManager sources;
    // Cyrillic is 1 column wide, "日本" is 4, and the accent on "é" (two characters) takes none.
    const FileId file = *sources.add("u.gijk", "let сўз = \"日本 e\xCC\x81\" + x\n");
    DiagnosticEngine diag(sources);
    diag.report(kError, find(sources, file, "x"), {"ў"}).note(0, find(sources, file, "日本"));
    CHECK_SAME(diag.render_terminal(), "error[E0999]: title ў\n"
                                       "  --> u.gijk:1:21\n"
                                       "   |\n"
                                       " 1 | let сўз = \"日本 e\xCC\x81\" + x\n"
                                       "   |            ----      ^ main\n"
                                       "   |            |\n"
                                       "   |            note: first\n"
                                       "   = help: do ў\n");
}

void hidden_characters_are_shown() {
    SourceManager sources;
    // A tab, an escape code, a right-to-left override, a broken byte.
    const FileId file = *sources.add("a\x1B[2J.gijk", "\tx\x1B\xE2\x80\xAE\xFFy");
    DiagnosticEngine diag(sources);
    diag.report(kError, find(sources, file, "y"), {"a\nb\x1B"});
    const std::string text = diag.render_terminal();
    CHECK(!contains(text, "\x1B") && !contains(text, "\xE2\x80\xAE") && !contains(text, "\xFF"));
    CHECK(contains(text, "title a b\xEF\xBF\xBD\n"));
    CHECK(contains(text, "   |         ^ main\n")); // 4 for the tab, then x and three replaced characters
    const std::string json = diag.render_json();
    CHECK(!contains(json, "\x1B") && !contains(json, "\xFF"));
    CHECK(contains(json, "a\\u001b[2J.gijk"));
}

void long_lines() {
    SourceManager sources;
    const std::string filler(5'000, 'a');
    const FileId file = *sources.add("long.gijk", "START" + filler + "MIDDLE" + filler + "END");
    { // one mark in the middle
        DiagnosticEngine diag(sources);
        diag.report(kError, find(sources, file, "MIDDLE"), {"x"});
        const std::string text = diag.render_terminal(40);
        CHECK_SAME(text, "error[E0999]: title x\n"
                         "  --> long.gijk:1:5006\n"
                         "   |\n"
                         " 1 | ...aaaaaaaaaaaaaaMIDDLEaaaaaaaaaaaaaa...\n"
                         "   |                  ^^^^^^ main\n"
                         "   = help: do x\n");
    }
    { // two marks too far apart: the line is shown twice, and both marks stay visible
        DiagnosticEngine diag(sources);
        diag.report(kError, find(sources, file, "END"), {"x"}).note(0, find(sources, file, "START"));
        const std::string text = diag.render_terminal(40);
        CHECK_SAME(text, "error[E0999]: title x\n"
                         "  --> long.gijk:1:10012\n"
                         "   |\n"
                         " 1 | STARTaaaaaaaaaaaaaaaaaaaaaaaaaaaaa...\n"
                         "   | ----- note: first\n"
                         " 1 | ...aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaEND\n"
                         "   |                                   ^^^ main\n"
                         "   = help: do x\n");
    }
    { // a mark wider than the window, and a silly width
        DiagnosticEngine diag(sources);
        diag.report(kError, {file, 0, sources.file(file).size()}, {"x"});
        CHECK(contains(diag.render_terminal(0), " 1 | STARTaaaaaaaaa...\n   | ^^^^^^^^^^^^^^ main\n"));
    }
}

void ends_of_files_and_lines() {
    SourceManager sources;
    const FileId file = *sources.add("a.gijk", "ab\n\ncd");
    DiagnosticEngine diag(sources);
    diag.report(kError, {file, 6, 6}, {"x"}).note(0, {file, 2, 3}).note(1, {file, 3, 3});
    CHECK_SAME(diag.render_terminal(), "error[E0999]: title x\n"
                                       "  --> a.gijk:3:3\n"
                                       "   |\n"
                                       " 1 | ab\n"
                                       "   |   - note: first\n"
                                       " 2 |\n"
                                       "   | - note: second\n"
                                       " 3 | cd\n"
                                       "   |   ^ main\n"
                                       "   = help: do x\n");

    // Several lines: marked to the end of the first. Outside the file: moved to its end.
    DiagnosticEngine more(sources);
    more.report(kError, {file, 1, 6}, {"x"});
    more.report(kError, {file, 90, 99}, {"x"});
    CHECK(contains(more.render_terminal(), " 1 | ab\n   |  ^ main\n"));
    CHECK(contains(more.render_terminal(), " 3 | cd\n   |   ^ main\n"));

    const FileId empty = *sources.add("empty.gijk", "");
    DiagnosticEngine none(sources);
    none.report(kError, {empty, 0, 0}, {"x"});
    CHECK(contains(none.render_terminal(), "--> empty.gijk:1:1\n   |\n 1 |\n   | ^ main\n"));
}

void other_files_and_wide_numbers() {
    SourceManager sources;
    const FileId a = *sources.add("a.gijk", "first\nhere\n");
    const FileId b = *sources.add("b.gijk", std::string(99, '\n') + "there\n");
    DiagnosticEngine diag(sources);
    diag.report(kError, find(sources, a, "here"), {"x"}).note(0, find(sources, b, "there"));
    CHECK_SAME(diag.render_terminal(), "error[E0999]: title x\n"
                                       "    --> a.gijk:2:1\n"
                                       "     |\n"
                                       "   2 | here\n"
                                       "     | ^^^^ main\n"
                                       "    ::: b.gijk:100:1\n"
                                       "     |\n"
                                       " 100 | there\n"
                                       "     | ----- note: first\n"
                                       "     = help: do x\n");
}

void warning_with_the_fixed_line() {
    SourceManager sources;
    const FileId file = *sources.add("a.gijk", "fn f():\n    count = 1\n");
    DiagnosticEngine diag(sources);
    const Span name = find(sources, file, "count");
    diag.report(kWarning, name).fix({file, name.start, name.start}, "var ");
    CHECK_SAME(diag.render_terminal(), "warning[W0999]: careful\n"
                                       "  --> a.gijk:2:5\n"
                                       "   |\n"
                                       " 2 |     count = 1\n"
                                       "   |     ^^^^^ here\n"
                                       "   = help: write it like this: `var count = 1`\n");
    CHECK(!diag.has_errors() && diag.warning_count() == 1);
}

void several_in_order() {
    SourceManager sources;
    const FileId file = *sources.add("a.gijk", "x\n");
    DiagnosticEngine diag(sources);
    CHECK(diag.render_terminal().empty());
    CHECK_SAME(diag.render_json(), "{\"diagnostics\":[],\"errors\":0,\"warnings\":0}\n");
    Diagnostic& first = diag.report(kError, {file, 0, 1}, {"1"});
    for (int i = 2; i <= 50; ++i) diag.report(kError, {file, 0, 1}, {std::to_string(i)});
    first.note(0, {file, 0, 1}); // still valid
    CHECK(diag.error_count() == 50);
    const std::string text = diag.render_terminal();
    CHECK(contains(text, "title 1\n") && text.find("title 2\n") < text.find("title 3\n"));
    CHECK(contains(text, "help: do 1\n\nerror[E0999]: title 2\n"));
}

void fixes() {
    const FixIt insert{{0, 1, 1}, "X"}, replace{{0, 1, 3}, "Y"}, remove{{0, 4, 5}, ""}, overlap{{0, 2, 4}, "Z"};
    const FixIt outside{{0, 5, 9}, "Q"}, backwards{{0, 3, 2}, "Q"};
    const FixIt good[] = {remove, insert, replace};
    CHECK_SAME(apply_fixes("abcde", good).value_or("none"), "aXYd");
    CHECK_SAME(apply_fixes("abcde", {}).value_or("none"), "abcde");
    const FixIt bad[] = {replace, overlap};
    CHECK(!apply_fixes("abcde", bad));
    CHECK(!apply_fixes("abcde", {&outside, 1}));
    CHECK(!apply_fixes("abcde", {&backwards, 1}));
}

} // namespace

int main() {
    e0302_matches_the_plan();
    two_spans_on_one_line();
    overlapping_and_equal_spans();
    utf8_columns();
    hidden_characters_are_shown();
    long_lines();
    ends_of_files_and_lines();
    other_files_and_wide_numbers();
    warning_with_the_fixed_line();
    several_in_order();
    fixes();
    return check::result();
}
