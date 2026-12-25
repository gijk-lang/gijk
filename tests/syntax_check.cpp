// Prints "accept" or "reject" for every file named on the command line. With --errors, also the messages.
// Accepted files are also formatted, and a mistake of the formatter is printed instead of "accept".
// tests/compare_parsers.py compares this with tools/gijk_parse.py.
#include "../fuzz/format_check.hpp"
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

int main(int argc, char** argv) {
    bool show = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--errors") {
            show = true;
            continue;
        }
        std::ifstream in(argv[i], std::ios::binary);
        if (!in) {
            std::printf("cannot open %s\n", argv[i]);
            return 2;
        }
        gijk::SourceManager sources;
        const auto file = sources.add(argv[i], {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
        gijk::DiagnosticEngine diag(sources);
        gijk::Interner names;
        gijk::parse(sources, *file, gijk::lex(sources, *file, names, diag), diag);
        const char* problem = gijk::format_problem(sources.file(*file).text());
        std::printf("%s %s\n", diag.has_errors() ? "reject" : problem != nullptr ? problem : "accept", argv[i]);
        if (show) std::fputs(diag.render_terminal().c_str(), stdout);
    }
}
