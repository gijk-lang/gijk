// Moves and drops: what the small steps look like, and which programs are rejected.
#include "core/diag.hpp"
#include "core/interner.hpp"
#include "hir/hir.hpp"
#include "sema/checker.hpp"

#include "check.hpp"

using namespace gijk;

namespace {

struct Result {
    std::string dump; // of the function f
    std::string codes;
    std::string shown;
    std::string fixed;
};

Result lowered(const std::string& text) {
    SourceManager sources;
    DiagnosticEngine diag(sources);
    Interner names;
    const FileId main = *sources.add("main.gijk", text);
    Program p = analyze(sources, main, names, diag, [](const std::string&) { return std::nullopt; }, false);
    Result out;
    if (!diag.has_errors()) {
        std::vector<hir::Function> functions = hir::lower(p, sources, names);
        hir::check_moves(p, names, functions, diag);
        for (const hir::Function& f : functions)
            if (p.functions[f.decl].module == 0 && names.text(p.functions[f.decl].name) == "f") out.dump = hir::dump(p, names, f);
    }
    for (const Diagnostic& d : diag.all()) out.codes += (out.codes.empty() ? "" : " ") + std::string(d.info().code);
    out.shown = diag.render_terminal();
    if (!diag.all().empty())
        if (const auto fixed = apply_fixes(text, diag.all()[0].fixes())) out.fixed = *fixed;
    return out;
}

// `eat` takes its list, `look` only reads it, and Loud says when it ends.
const std::string kHelpers = "enum Oops:\n    Bad\n"
                             "enum Job:\n    Named(name: String)\n    Pair(a: List<i64>, b: List<i64>)\n    Idle\n"
                             "struct Loud:\n    n: i64\n    fn drop(self: inout Loud):\n        print(self.n)\n"
                             "struct Box:\n    items: List<i64>\n    n: i64\n"
                             "fn eat(xs: List<i64>):\n    print(xs.len)\n"
                             "fn look(xs: view List<i64>) -> i64:\n    return xs[0]\n"
                             "fn risky(n: i64) -> List<i64> ! Oops:\n    if n > 9:\n        return Oops.Bad\n    return [n]\n";

std::string body(const std::string& head, const std::string& lines) {
    std::string out = kHelpers + head + "\n    ";
    for (const char c : lines) {
        out += c;
        if (c == '\n') out += "    ";
    }
    return out + "\n";
}
std::string steps(const std::string& head, const std::string& lines) {
    const Result r = lowered(body(head, lines));
    return r.shown.empty() ? r.dump.substr(r.dump.find('\n') + 1) : r.shown;
}
std::string codes(const std::string& lines, const std::string& head = "fn f(c: bool, xs: List<i64>):") {
    return lowered(body(head, lines)).codes;
}

void drops() {
    // The last one first.
    CHECK_SAME(steps("fn f():", "let a = [1]\nlet b = [2]\nprint(a.len)"),
               "    let a: List<i64> = [1]\n"
               "    let b: List<i64> = [2]\n"
               "    show(len(view a))\n"
               "    show(\"\\n\")\n"
               "    drop b\n"
               "    drop a\n");
    // return computes its value first, then ends every variable.
    CHECK_SAME(steps("fn f(c: bool) -> i64:", "let a = [1]\nif c:\n    let b = [2]\n    return b[0]\nreturn a[0]"),
               "    let a: List<i64> = [1]\n"
               "    if c\n"
               "        let b: List<i64> = [2]\n"
               "        return b[check 0]\n"
               "        after the value is ready\n"
               "            drop b\n"
               "            drop a\n"
               "    return a[check 0]\n"
               "    after the value is ready\n"
               "        drop a\n");
    // break and continue end the variables of the loop.
    CHECK_SAME(steps("fn f():", "let a = [1]\nfor i in 0..3:\n    let b = [i]\n    if i == 1:\n        continue\n    if i == 2:\n        break"),
               "    let a: List<i64> = [1]\n"
               "    for i in 0..3\n"
               "        let b: List<i64> = [i]\n"
               "        if (i == 1)\n"
               "            drop b\n"
               "            continue\n"
               "        if (i == 2)\n"
               "            drop b\n"
               "            break\n"
               "        drop b\n"
               "    drop a\n");
    // try ends them too, and only those that have a value by then.
    CHECK_SAME(steps("fn f() -> void ! Oops:", "let a = [1]\nlet b = try risky(1)\nlet c = [3]"),
               "    let a: List<i64> = [1]\n"
               "    let %result3: List<i64> ! Oops = risky(1)\n"
               "    if not is_ok(%result3)\n"
               "        return error(%result3.error)\n"
               "        after the value is ready\n"
               "            drop a\n"
               "    let b: List<i64> = move %result3.ok\n"
               "    let c: List<i64> = [3]\n"
               "    return ok(nothing)\n"
               "    after the value is ready\n"
               "        drop c\n"
               "        drop b\n"
               "        drop a\n");
    // A new value replaces the old one, which ends first.
    CHECK_SAME(steps("fn f():", "var a = [1]\na = [2]\neat(a)\na = [3]"),
               "    let a: List<i64> = [1]\n"
               "    let %value1: List<i64> = [2]\n"
               "    drop a\n"
               "    a = move %value1\n"
               "    eat(move a)\n"
               "    let %value2: List<i64> = [3]\n"
               "    a = move %value2\n"
               "    drop a\n");
    // A value without a name ends with its statement.
    CHECK_SAME(steps("fn f():", "print(look([1, 2]))"),
               "    let %value0: List<i64> = [1, 2]\n"
               "    show(look(view %value0))\n"
               "    show(\"\\n\")\n"
               "    drop %value0\n");
}

void moves_in_branches() {
    // After the if it depends on the path, so the program keeps track while it runs.
    CHECK_SAME(steps("fn f(c: bool, xs: List<i64>):", "if c:\n    eat(xs)\nprint(1)"),
               "    if c\n"
               "        eat(move xs)\n"
               "    show(1)\n"
               "    show(\"\\n\")\n"
               "    drop xs if it has a value\n");
    CHECK_SAME(steps("fn f(j: Job, xs: List<i64>):", "match j:\n    Named(n) -> eat(xs)\n    Pair(a, b) -> print(a.len)\n    Idle -> print(0)"),
               "    if j is Named\n"
               "        let n: view String = view j.Named.name\n"
               "        eat(move xs)\n"
               "    else\n"
               "        if j is Pair\n"
               "            let a: view List<i64> = view j.Pair.a\n"
               "            let b: view List<i64> = view j.Pair.b\n"
               "            show(len(view *a))\n"
               "            show(\"\\n\")\n"
               "        else\n"
               "            block\n"
               "                show(0)\n"
               "                show(\"\\n\")\n"
               "    drop xs if it has a value\n"
               "    drop j\n");

    CHECK_SAME(codes("eat(xs)\nprint(xs.len)"), "E0310");
    CHECK_SAME(codes("if c:\n    eat(xs)\nprint(xs.len)"), "E0310");
    CHECK_SAME(codes("if c:\n    eat(xs)\nelse:\n    print(xs.len)"), "");
    CHECK_SAME(codes("if c:\n    eat(xs)\n    return\nprint(xs.len)"), "");
    CHECK_SAME(codes("let ys = xs\nprint(ys.len)"), "");
    CHECK_SAME(codes("let ys = xs\nprint(xs.len)"), "E0310");
    CHECK_SAME(codes("var ys = xs\neat(ys)\nys = [1]\nprint(ys.len)"), "");
    CHECK_SAME(codes("match c:\n    true -> eat(xs)\n    false -> print(1)\nprint(xs.len)"), "E0310");
    CHECK_SAME(codes("match c:\n    true -> eat(xs)\n    false -> eat(xs)"), "");
    CHECK_SAME(codes("let n = 5\nmatch n:\n    1 if xs.len > 0 -> eat(xs)\n    2 -> print(xs.len)\n    _ -> eat(xs)"), "");
    CHECK_SAME(codes("let ok = c and look(xs) > 1\neat(xs)\nprint(ok)"), "");
}

void moves_in_loops() {
    CHECK_SAME(codes("for i in 0..3:\n    eat(xs)"), "E0312");
    CHECK_SAME(codes("while c:\n    eat(xs)"), "E0312");
    CHECK_SAME(codes("while c:\n    eat(xs)\n    break"), "");
    CHECK_SAME(codes("for i in 0..3:\n    if i == 1:\n        eat(xs)\n        return"), "");
    CHECK_SAME(codes("for i in 0..3:\n    eat(xs)\n    break\nprint(xs.len)"), "E0310");
    CHECK_SAME(codes("var ys = xs\nfor i in 0..3:\n    eat(ys)\n    ys = [i]"), "");
    CHECK_SAME(codes("var ys = xs\nfor i in 0..3:\n    print(ys.len)\n    eat(ys)\n    if c:\n        continue\n    ys = [i]"), "E0310");
    CHECK_SAME(codes("for i in 0..3:\n    for j in 0..3:\n        eat(xs.copy())"), "");
}

void values_that_are_set_later() {
    const std::string head = "fn f(c: bool):";
    CHECK_SAME(codes("let a: i64\nif c:\n    a = 1\nelse:\n    a = 2\nprint(a)", head), "");
    CHECK_SAME(codes("let a: i64\nif c:\n    a = 1\nprint(a)", head), "E0311");
    CHECK_SAME(codes("let a: i64\nif c:\n    a = 1\nelse:\n    return\nprint(a)", head), "");
    CHECK_SAME(codes("let a: i64\nfor i in 0..3:\n    a = i\nprint(a)", head), "E0313 E0311");
    CHECK_SAME(codes("let a: i64\na = 1\na = 2", head), "E0313");
    CHECK_SAME(codes("var a: i64\na = 1\na = 2\nprint(a)", head), "");
    CHECK_SAME(codes("let a: List<i64>\nif c:\n    a = [1]\nprint(1)", head), "");
}

void parts() {
    CHECK_SAME(codes("let a = b.items", "fn f(b: Box):"), "E0314");
    CHECK_SAME(codes("let a = b.items.copy()\nlet n = b.n", "fn f(b: Box):"), "");
    CHECK_SAME(codes("let a = xs[0]", "fn f(xs: List<String>):"), "E0314");
    CHECK_SAME(codes("let a = view xs[0]", "fn f(xs: List<String>):"), "");
    CHECK_SAME(codes("let a = x ?? \"none\"", "fn f(x: ?String):"), "");
    CHECK_SAME(codes("if x != none:\n    let y = x\n    print(y)\nprint(x == none)", "fn f(x: ?String):"), "E0310");
}

void messages() {
    const Result r = lowered("fn eat(xs: List<i64>):\n    print(xs.len)\n\nfn f():\n    let xs = [1]\n    eat(xs)\n    print(xs.len)\n");
    CHECK_SAME(r.shown,
               "error[E0310]: `xs` was given away, so it cannot be used any more\n"
               "  --> main.gijk:7:11\n"
               "   |\n"
               " 6 |     eat(xs)\n"
               "   |         -- note: it moved here\n"
               " 7 |     print(xs.len)\n"
               "   |           ^^ it has no value here\n"
               "   = help: give away a copy instead: `eat(xs.copy())`\n");
    CHECK_SAME(lowered(r.fixed).shown, "");
    for (const char* lines : {"for i in 0..3:\n    eat(xs)", "let b = Box.{ items: xs, n: 1 }\nlet a = b.items\nprint(b.n)"}) {
        const Result wrong = lowered(body("fn f(xs: List<i64>):", lines));
        CHECK(!wrong.codes.empty());
        CHECK_SAME(lowered(wrong.fixed).shown, "");
    }
}

} // namespace

int main() {
    drops();
    moves_in_branches();
    moves_in_loops();
    values_that_are_set_later();
    parts();
    messages();
    return check::result();
}
