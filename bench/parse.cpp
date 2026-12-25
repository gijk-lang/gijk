// Measures lexing plus parsing of a generated file of 100,000 lines, on one core.
//   cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
//   cmake --build build-release --config Release --target bench_parse
#include "core/diag.hpp"
#include "core/interner.hpp"
#include "core/source.hpp"
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr int kLines = 100'000;
constexpr int kRuns = 21;

// One piece of ordinary code. $ becomes a number, so that every piece has names of its own.
constexpr std::string_view kPiece = R"(
// Everything about item $.
pub struct Item$:
    id: u64
    name: String
    cents: i64 = 0

pub enum Problem$:
    Missing(path: String)
    TooLarge(size: usize, limit: usize)

fn total_$(items: view List<Item$>, limit: i64) -> i64:
    var sum: i64 = 0
    for item in items:
        if item.cents > limit and not item.name.is_empty():
            sum += item.cents * 2 + 1
        else if item.id == 0x_ff:
            continue
        else:
            sum -= 1
    return sum

fn load_$(path: str) -> List<Item$> ! Problem$ with IO.File, Alloc:
    let text = io.read_file(path) catch:
        return Problem$.Missing(path.copy())
    let names = text.lines().map(|line| line.trim()).filter(|line| line.len > 0)
    print("read {names.len} lines from {path}")
    match names.first():
        none -> print("nothing")
        name -> print(name)
    return [Item$.{ id: $, name: names[0].copy(), cents: 100 }]
)";

std::string generate() {
    std::string text;
    int lines = 0;
    for (int piece = 0; lines < kLines; ++piece) {
        const std::string number = std::to_string(piece);
        for (const char c : kPiece) {
            if (c == '$') text += number;
            else text += c;
            if (c == '\n' && ++lines == kLines) break;
        }
    }
    return text;
}

} // namespace

int main() {
    using namespace gijk;
    using Clock = std::chrono::steady_clock;

    SourceManager sources;
    const FileId file = *sources.add("generated.gijk", generate());
    std::vector<double> lexing, parsing, both;
    std::size_t tokens = 0, nodes = 0;
    for (int i = 0; i < kRuns; ++i) {
        DiagnosticEngine diag(sources);
        Interner names;
        const auto start = Clock::now();
        const TokenList list = lex(sources, file, names, diag);
        const auto middle = Clock::now();
        const Ast ast = parse(sources, file, list, diag);
        const auto end = Clock::now();
        if (diag.has_errors()) {
            std::fputs(diag.render_terminal().c_str(), stderr);
            return 1;
        }
        const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
        lexing.push_back(ms(start, middle));
        parsing.push_back(ms(middle, end));
        both.push_back(ms(start, end));
        tokens = list.tokens.size();
        nodes = ast.size();
    }

    const auto median = [](std::vector<double> v) {
        std::sort(v.begin(), v.end());
        return v[v.size() / 2];
    };
    const double time = median(both);
#ifndef NDEBUG
    std::puts("This is a debug build. The numbers below mean nothing; use a release build.");
#endif
    std::printf("%d lines, %zu bytes, %zu tokens, %zu tree nodes\n", kLines, sources.file(file).text().size(), tokens, nodes);
    std::printf("lexing %.1f ms, parsing %.1f ms, together %.1f ms (medians of %d runs, fastest %.1f ms)\n", median(lexing),
                median(parsing), time, kRuns, *std::min_element(both.begin(), both.end()));
    std::printf("%.1f million lines per second\n", kLines / time / 1000.0);
}
