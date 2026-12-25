#include "fmt/printer.hpp"

#include "../fuzz/format_check.hpp"
#include "check.hpp"
#include "frontend/lexer.hpp"

#include <algorithm>
#include <filesystem>
#include <vector>

using namespace gijk;

namespace {

// The new text, or the codes of the errors.
std::string formatted(std::string_view text) {
    SourceManager sources;
    DiagnosticEngine diag(sources);
    Interner names;
    const auto result = format(sources, *sources.add("a.gijk", std::string(text)), names, diag);
    std::string errors;
    for (const Diagnostic& d : diag.all()) errors += std::string(d.info().code) + '\n';
    return result ? *result : errors;
}

// `want` must also stay as it is.
#define CHECK_FMT(text, want)             \
    do {                                  \
        CHECK_SAME(formatted(text), want); \
        CHECK_SAME(formatted(want), want); \
    } while (false)

void blocks() {
    CHECK_FMT("fn f() { if a { b } else if c { d } else { e } }",
              "fn f():\n    if a:\n        b\n    else if c:\n        d\n    else:\n        e\n");
    CHECK_FMT("fn f() {\n  while a { b() } c()\n  match x { A, B -> 1\n _ { d } }\n}\n",
              "fn f():\n    while a:\n        b()\n    c()\n    match x:\n        A, B -> 1\n        _:\n            d\n");
    CHECK_FMT("fn f():\n  a\n  if b:\n     c\n", "fn f():\n    a\n    if b:\n        c\n");
    CHECK_FMT("fn f() { let x = a catch |e| { return e } }", "fn f():\n    let x = a catch |e|:\n        return e\n");
    // Only { } can be used inside brackets, in a text, and when the line goes on.
    CHECK_FMT("fn f():\n  g(|x|{x}, |y| {\n  y\n  z })\n", "fn f():\n    g(|x| { x }, |y| {\n        y\n        z\n    })\n");
    CHECK_FMT("fn f():\n  a catch {b} ?? c\n", "fn f():\n    a catch { b } ?? c\n");
    CHECK_FMT("fn f() { \"{g(|x|{x})}\" }", "fn f():\n    \"{g(|x| { x })}\"\n");
    // This `{ }` cannot become ":", and a file has one style, so all of them stay.
    CHECK_FMT("fn f() { if match a { A -> true } { b }\nc }",
              "fn f() {\n    if match a { A -> true } { b }\n    c\n}\n");
}

void declarations() {
    CHECK_FMT("import a\nimport b\nlet A=1\nlet B=2\nfn f() {x}\n\n\n\nenum E { A }",
              "import a\nimport b\n\nlet A = 1\nlet B = 2\n\nfn f():\n    x\n\nenum E:\n    A\n");
    CHECK_FMT("struct S { a: i32\n b: ?T = none\n fn f() { x } fn g() { y } c: u8 }",
              "struct S:\n    a: i32\n    b: ?T = none\n\n    fn f():\n        x\n\n    fn g():\n        y\n\n    c: u8\n");
    CHECK_FMT("@a @b(1,n=2)\n\npub  fn f<T:A+B,comptime N:u8>( a:view [T ; 4],b:fn( T )->?A ! B )->(A,B) from a,b with IO.Net,B{x}",
              "@a\n@b(1, n = 2)\npub fn f<T: A + B, comptime N: u8>(a: view [T; 4], b: fn(T) -> ?A ! B) -> (A, B) from a, b with IO.Net, B:\n    x\n");
    CHECK_FMT("extern  \"C\" fn a()\nextern \"C\" fn b()\nextern \"C\" { fn c() }",
              "extern \"C\" fn a()\nextern \"C\" fn b()\n\nextern \"C\":\n    fn c()\n");
}

void spaces() {
    const auto line = [](std::string_view code) {
        std::string all = formatted("fn f():\n    " + std::string(code) + "\n");
        return all.starts_with("fn f():\n    ") ? all.substr(12, all.size() - 13) : all;
    };
    CHECK_SAME(line("a+b*-c-  d"), "a + b * -c - d");
    CHECK_SAME(line("not  a and(b)or - 1 .. 2 > ~ d"), "not a and (b) or -1..2 > ~d");
    CHECK_SAME(line("a>>b>=c"), "a >> b >= c");
    CHECK_SAME(line("a  +%=b"), "a +%= b");
    CHECK_SAME(line("a[ 1 .. ][ .. ][x]( 1 , n=2, )"), "a[1..][..][x](1, n = 2,)");
    CHECK_SAME(line("P.{x:1,y:.{ }}"), "P.{ x: 1, y: .{} }");
    CHECK_SAME(line("a|  |x,y:T|x|b"), "a | |x, y: T| x | b");
    CHECK_SAME(line("|  |[1,2 ]"), "|| [1, 2]");
    CHECK_SAME(line("a.b<List<T> ,3>( c )>d"), "a.b<List<T>, 3>(c) > d");
    CHECK_SAME(line("\"{ a+b }{c}\""), "\"{a + b}{c}\"");
    CHECK_SAME(line("let(a,b):(A,B)=try view c"), "let (a, b): (A, B) = try view c");
    CHECK_SAME(line("a??return   b using  r"), "a ?? return b using r");
    CHECK_SAME(line("1 .e2()"), "1 .e2()"); // "1.e2" would be a number
}

void line_breaks() {
    CHECK_FMT("let a = f(1,\n2, [\n3,\n\n\n4\n],\n)\n", "let a = f(1,\n    2, [\n        3,\n\n        4\n    ],\n)\n");
    CHECK_FMT("fn f(\na: b,\n) {\nlet x = a\n.b()\n.c(|x| {\ny })\nlet z = a +\nb }",
              "fn f(\n    a: b,\n):\n    let x = a\n        .b()\n        .c(|x| {\n            y\n        })\n    let z = a +\n        b\n");
    CHECK_FMT("\n\nfn f():\n\n    a\n\n\n\n    b\n\n\n", "fn f():\n    a\n\n    b\n");
    // The line ends of the file are kept.
    CHECK_FMT("fn f() {\r\n  a\r\n  // b  \r\n}\r\n", "fn f():\r\n    a\r\n    // b\r\n");
}

void comments() {
    CHECK_FMT("// a\n\n\n// b", "// a\n\n// b\n");
    CHECK_SAME(formatted("\n"), "");
    CHECK_FMT("// a\nfn f() { // b\n// c\nx // d   \n// e\n} // f\n// g\nfn h(/*i*/a /*j*/, b) { /*k*/ y } // l",
              "// a\nfn f():  // b\n    // c\n    x  // d\n    // e\n    // f\n\n// g\nfn h(/*i*/ a /*j*/, b): /*k*/\n    y  // l\n");
    // Without { }, the column tells where a comment belongs.
    CHECK_FMT("fn f():\n  if a:\n      b\n      // c\n   // d\n  // e\n// g\nlet x = 1",
              "fn f():\n    if a:\n        b\n        // c\n    // d\n    // e\n\n// g\nlet x = 1\n");
    CHECK_FMT("fn f():\n  a\n// b\n\n// c\nfn g():\n  d", "fn f():\n    a\n// b\n\n// c\nfn g():\n    d\n");
    CHECK_FMT("fn f():\n  if a:\n    b\n  // c\n  else:\n    d", "fn f():\n    if a:\n        b\n    // c\n    else:\n        d\n");
    CHECK_FMT("fn f():\n  g(a, // b\n// c\nd // e\n  // f\n)\n  h // i\n   .j()",
              "fn f():\n    g(a,  // b\n        // c\n        d  // e\n        // f\n    )\n    h  // i\n        .j()\n");
    CHECK_FMT("/* a\n  b */ fn f() { x }", "/* a\n  b */ fn f():\n    x\n");
    CHECK_FMT("@a // b\n@c /* d */ fn f() { x }", "@a  // b\n@c /* d */\nfn f():\n    x\n");
}

void mistakes() {
    CHECK_SAME(formatted("fn f():\n    let = 1\n    a + * b\n"), "E0101\nE0101\n");
    CHECK_SAME(formatted("fn f():\n    \"a\n"), "E0008\n");
}

std::vector<std::string> accepted_files() {
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(GIJK_TEST_DIR "/syntax/accept")) paths.push_back(entry.path());
    std::sort(paths.begin(), paths.end());
    std::vector<std::string> texts;
    for (const auto& path : paths) texts.push_back(check::read("syntax/accept/" + path.filename().string()));
    CHECK(texts.size() >= 20);
    return texts;
}

void every_example() {
    // The examples of the plan are written in this layout already, apart from the spaces before some comments.
    const std::string showcase = check::read("syntax/accept/plan_showcase.gijk");
    CHECK_SAME(formatted(showcase), showcase);
    CHECK_SAME(formatted(check::read("syntax/accept/showcase_braces.gijk")), showcase);

    // Every example with random comments, spaces and line breaks wherever they are allowed.
    std::uint32_t state = 7;
    const auto one_in = [&](std::uint32_t n) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state % n == 0;
    };
    for (const std::string& text : accepted_files()) {
        CHECK(format_problem(text) == nullptr);
        SourceManager sources;
        DiagnosticEngine diag(sources);
        Interner names;
        const TokenList list = lex(sources, *sources.add("a.gijk", text), names, diag);
        for (int round = 0; round < 60; ++round) {
            std::string changed;
            std::uint32_t last = 0;
            int brackets = 0, texts = 0;
            for (const Token& t : list.tokens) {
                if (t.start == t.end) continue;
                const std::string gap = text.substr(last, t.start - last);
                changed += gap;
                if (texts == 0 && t.space_before && one_in(12)) changed += one_in(2) ? "/* c */ " : "  ";
                if (texts == 0 && gap.find('\n') != std::string::npos && one_in(8)) {
                    changed.resize(changed.size() - gap.size() < changed.size() ? changed.rfind('\n') : changed.size());
                    changed += " // d\n" + std::string(one_in(2) ? "" : "      // e\n\n") + gap.substr(gap.rfind('\n') + 1);
                }
                if (texts == 0 && brackets > 0 && t.space_before && one_in(12)) changed += one_in(2) ? "\n" : "// f\n";
                brackets += (t.kind == Tok::LeftParen) - (t.kind == Tok::RightParen);
                texts += (t.kind == Tok::StringHead) - (t.kind == Tok::StringTail);
                changed += text.substr(t.start, t.end - t.start);
                last = t.end;
            }
            if (const char* problem = format_problem(changed)) {
                CHECK_SAME(problem + std::string(" in:\n") + changed, "");
                return;
            }
        }
    }
}

} // namespace

int main() {
    blocks();
    declarations();
    spaces();
    line_breaks();
    comments();
    mistakes();
    every_example();
    return check::result();
}
