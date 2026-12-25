// The memory rules of plan section 2.5: which programs are rejected, with which code, and what the user sees.
#include "core/diag.hpp"
#include "core/interner.hpp"
#include "hir/hir.hpp"
#include "sema/checker.hpp"
#include "verify/check_program.hpp"
#include "verify/fix.hpp"
#include "verify/hir_sanity.hpp"

#include "check.hpp"

using namespace gijk;

namespace {

struct Result {
    std::string codes, shown, fixed;
    std::string sane; // what hir_sanity says, when there are no errors
};

using Damage = void (*)(hir::Function&); // changes the program before hir_sanity looks at it

Result verified(const std::string& text, const std::string& file = "main.gijk", Damage damage = nullptr) {
    SourceManager sources;
    DiagnosticEngine diag(sources);
    Interner names;
    const FileId main = *sources.add(file, text);
    Result out;
    Program p = analyze(sources, main, names, diag, [](const std::string&) { return std::nullopt; }, false);
    if (!diag.has_errors()) {
        std::vector<hir::Function> functions = verify::check_program(p, sources, names, diag);
        if (!diag.has_errors()) {
            for (hir::Function& f : functions)
                if (damage != nullptr && !p.modules[p.functions[f.decl].module].is_std) damage(f);
            out.sane = verify::hir_sanity(p, sources, names, functions);
            if (damage == nullptr) CHECK_SAME(out.sane, "");
        }
    }
    for (const Diagnostic& d : diag.all()) out.codes += (out.codes.empty() ? "" : " ") + std::string(d.info().code);
    out.shown = diag.render_terminal();
    if (!diag.all().empty())
        if (const auto fixed = apply_fixes(text, diag.all()[0].fixes())) out.fixed = *fixed;
    return out;
}

const std::string kHelpers = "enum Oops:\n    Bad\n"
                             "enum Job:\n    Named(name: String)\n    Idle\n"
                             "struct Box:\n    items: List<String>\n    name: String\n    n: i64\n"
                             "fn eat(xs: List<String>):\n    print(xs.len)\n"
                             "fn look(xs: view List<String>) -> usize:\n    return xs.len\n"
                             "fn keep(names: inout List<String>, s: String):\n    names.append(s)\n"
                             "fn both(a: inout List<String>, b: inout List<String>):\n    a.append(b.pop() ?? \"\")\n"
                             "fn first(xs: view List<String>) -> str:\n    return xs[0]\n"
                             "fn slot(xs: inout List<String>) -> inout String:\n    return inout xs[0]\n"
                             "fn half(ns: inout [i64]):\n    ns[0] = 1\n"
                             "fn grow(s: inout String, t: str):\n    s.push(t)\n"
                             "fn make(r: inout Region) -> List<String> from r:\n    return List<String>.new() using r\n"
                             "fn risky(s: String) -> String ! Oops from s:\n    if s.len > 9:\n        return Oops.Bad\n    return s\n";

std::string body(const std::string& lines, const std::string& head) {
    std::string out = kHelpers + head + "\n    ";
    for (const char c : lines) {
        out += c;
        if (c == '\n') out += "    ";
    }
    return out + "\n";
}
std::string codes(const std::string& lines, const std::string& head = "fn f(c: bool, xs: List<String>, ys: List<String>):") {
    return verified(body(lines, head)).codes;
}

#define ACCEPTED(...) CHECK_SAME(codes(__VA_ARGS__), "")
#define REJECTED(code, ...) CHECK_SAME(codes(__VA_ARGS__), code)

// Sorting and sets move, change and end values like every other method.
void lists_and_sets() {
    const std::string head = "fn f(s: inout Set<String>, xs: inout List<String>):";
    REJECTED("E0310", "let a = \"x\".copy()\nlet b = s.insert(a)\nprint(a)", head);
    REJECTED("E0304", "for x in s:\n    let b = s.insert(x.copy())", head);
    REJECTED("E0304 E0303", "for x in s:\n    let b = s.remove(x)", head); // and `x` is a part of `s`
    REJECTED("E0302", "region r:\n    let a = \"x{1}\" using r\n    let b = s.insert(a)", head);
    REJECTED("E0304", "let x = view xs[0]\nxs.sort()\nprint(x)", head);
    REJECTED("E0304", "let x = view xs[0]\nxs.reverse()\nprint(x)", head);
    ACCEPTED("for x in s:\n    print(x)\nlet b = s.insert(\"a\".copy())\nprint(s.union(s).len)", head);
    ACCEPTED("xs.sort()\nlet x = view xs[0]\nprint(xs.contains(x))\nprint(xs.join(x))", head);
    ACCEPTED("region r:\n    var t = Set<String>.new() using r\n    let b = t.insert(\"x{1}\" using r)", head);
}

void rule_1_views_are_not_stored() {
    CHECK_SAME(verified("struct S:\n    v: view String\n").codes, "E0301");
    CHECK_SAME(verified("struct S:\n    v: ?str\n").codes, "E0301");
    CHECK_SAME(verified("enum E:\n    A(v: str)\n").codes, "E0301");
    CHECK_SAME(verified("struct S:\n    v: List<str>\n").codes, "E0301");
    CHECK_SAME(verified("fn f(xs: view List<str>):\n    print(xs.len)\n").codes, "E0301");
    CHECK_SAME(verified("fn f(xs: inout str):\n    print(xs.len)\n").codes, "E0301");
    CHECK_SAME(verified("struct Box<T>:\n    v: T\nfn f(s: str):\n    let b = Box<str>.{ v: s }\n").codes, "E0301");
    CHECK_SAME(verified("fn id<T>(v: T) -> T from v:\n    return v\nfn f(s: str):\n    let b = id<str>(s)\n").codes, "E0301");
    REJECTED("E0301", "var zs = List<view String>.new()\nprint(zs.len)");
    REJECTED("E0301", "var m = Map<String, str>.new()\nm.insert(\"a\", \"b\")");
    // Views in variables, results, tuples and optionals are fine, and handles are plain data (Rule 5).
    ACCEPTED("let v = view xs[0]\nlet t = (v, 1)\nlet o = xs.get(0)\nprint(o != none)\nprint(v)");
    CHECK_SAME(verified("struct Node:\n    next: ?Handle<Node>\n    n: i64\nfn f(p: view Pool<Node>, h: Handle<Node>):\n    print(p.get(h) != none)\n").codes, "");
    ACCEPTED("let pairs = [(\"x\", 1), (\"y\", 2)]\nprint(pairs.len)"); // a text in a list owns its memory
}

void rule_2_values_stay_in_their_region() {
    const std::string head = "fn f(c: bool):";
    REJECTED("E0302", "var xs = List<String>.new()\nregion r:\n    xs.append(\"a{1}\" using r)", head);
    // A number of the caller can change on one path only.
    ACCEPTED("if n > 2:\n    n = 1\nfor i in 0..3:\n    n += i", "fn g(n: inout i64):");
    ACCEPTED("if n > 2:\n    n = 1\nh(inout xs, inout n)", "fn h(xs: inout List<String>, n: inout i64):\n    n += 1\nfn g(xs: inout List<String>, n: inout i64):");
    REJECTED("E0302", "let mine = List<String>.new() using r\nif n > 2:\n    xs = mine", "fn g(xs: inout List<String>, r: inout Region, n: i64):");
    REJECTED("E0302", "var xs = List<String>.new()\nregion r:\n    keep(inout xs, \"a{1}\" using r)", head);
    ACCEPTED("region r:\n    var xs = List<String>.new() using r\n    xs.append(\"a{1}\" using r)\n    xs.append(\"b{1}\")\n    print(xs.len)", head);
    ACCEPTED("region a:\n    let s = \"a{1}\" using a\n    region b:\n        var xs = List<String>.new() using b\n        xs.append(s)\n        print(xs.len)", head);
    REJECTED("E0302", "region a:\n    var xs = List<String>.new() using a\n    region b:\n        let s = \"a{1}\" using b\n        xs.append(s)", head);
    // The same through every way to store something.
    const std::string open = "var n = List<String>.new()\nregion r:\n    let s = \"a{1}\" using r\n    ";
    REJECTED("E0302", open + "n = [s]\n", head);
    REJECTED("E0302", "var b = Box.{ items: [], name: \"\", n: 0 }\nregion r:\n    b.name = \"a{1}\" using r", head);
    REJECTED("E0302", "var b = Box.{ items: [], name: \"\", n: 0 }\nregion r:\n    b = Box.{ items: [], name: \"a{1}\" using r, n: 0 }\nprint(b.n)", head);
    REJECTED("E0302", "var n = Map<String, String>.new()\nregion r:\n    n.insert(\"a\", \"a{1}\" using r)", head);
    REJECTED("E0302", "var n = Map<String, String>.new()\nregion r:\n    n.insert(\"a{1}\" using r, \"a\")", head);
    REJECTED("E0302", "var n = Pool<String>.new()\nregion r:\n    let h = n.insert(\"a{1}\" using r)", head);
    REJECTED("E0302", "var n: ?String = none\nregion r:\n    n = \"a{1}\" using r\nprint(n ?? \"\")", head);
    REJECTED("E0302", "var n = [\"\"]\nregion r:\n    n[0] = \"a{1}\" using r", head);
    REJECTED("E0302", "var n = [\"\"]\nregion r:\n    let p = inout n[0]\n    grow(inout p, \"x\")\n    for x in inout n:\n        x = \"a{1}\" using r", head);
    // What comes out of a list lives where the list lives.
    REJECTED("E0302", "var n = List<String>.new()\nregion r:\n    var m = List<String>.new() using r\n    n.append(m.pop() ?? \"\")", head);
    // A value of a region is gone after it, but nothing happens when nobody asks for it.
    REJECTED("E0302", "var n = List<String>.new()\nregion r:\n    n = List<String>.new() using r\nprint(n.len)", head);
    ACCEPTED("var n = List<String>.new()\nregion r:\n    n = List<String>.new() using r\n    print(n.len)\nn = [\"a\"]\nprint(n.len)", head);
    REJECTED("E0302", "var n = List<String>.new()\nregion r:\n    if c:\n        n = List<String>.new() using r\n    print(n.len)", head);
    // All `inout` arguments share one region.
    REJECTED("E0302", "var n = List<String>.new()\nregion r:\n    var m = List<String>.new() using r\n    both(inout n, inout m)", head);
    ACCEPTED("region r:\n    var n = List<String>.new() using r\n    var m = List<String>.new() using r\n    both(inout n, inout m)", head);
    // Parameters: only the caller knows where they live.
    REJECTED("E0302", "xs.append(s)", "fn f(xs: inout List<String>, ys: List<String>, s: String) -> List<String> from ys:\n    var zs = ys\n    zs.append(s)\n    return zs\nfn g(xs: inout List<String>, s: String):");
    ACCEPTED("xs.append(s)", "fn g(xs: inout List<String>, s: String):");
    REJECTED("E0302", "let mine = List<String>.new() using r\nxs = mine", "fn g(xs: inout List<String>, r: inout Region):");
}

void from_on_signatures() {
    // One parameter that can give the result its memory: a missing `from` means that one.
    ACCEPTED("return s", "fn g(s: String) -> String:");
    ACCEPTED("return s", "fn g(s: String, n: i64, t: str, v: view List<String>) -> String:");
    const std::string shout = "fn shout(s: String) -> String:\n    return \"{s}!\"\nfn f(xs: inout List<String>, s: String):";
    ACCEPTED("xs.append(shout(s))", shout);
    REJECTED("E0302", "region r:\n    xs.append(shout(\"a{1}\" using r))", shout);
    ACCEPTED("region r:\n    xs.append(shout(\"a{1}\" using r).copy())", shout);
    // Several, or one that stays with the caller: it must be written.
    REJECTED("E0302", "return s", "fn g(s: String, t: String) -> String:");
    ACCEPTED("return s", "fn g(s: String, t: String) -> String from s:");
    REJECTED("E0302", "return s", "fn g(s: String, xs: inout List<String>) -> String:");
    REJECTED("E0302", "return s", "fn g(s: String, r: inout Region) -> String:");
    // Code without regions gets a message without that word.
    const std::string plain = verified("fn g(s: String, t: String) -> String:\n    return s\n").shown;
    CHECK(plain.find("-> String from s:") != std::string::npos);
    CHECK(plain.find("region") == std::string::npos);
    ACCEPTED("return s", "fn g(s: String) -> String from s:");
    REJECTED("E0302", "return xs.pop()", "fn g(xs: inout List<String>) -> ?String:");
    ACCEPTED("return xs.pop()", "fn g(xs: inout List<String>) -> ?String from xs:");
    REJECTED("E0302", "return List<String>.new() using r", "fn g(r: inout Region) -> List<String>:");
    REJECTED("E0302", "region r:\n    return List<String>.new() using r", "fn g() -> List<String>:");
    // One parameter to look at: `from` says nothing new.
    ACCEPTED("return s.trim()", "fn g(s: str) -> str:");
    ACCEPTED("return view xs[0]", "fn g(xs: view List<String>, n: i64) -> view String:");
    ACCEPTED("return \"plain\"", "fn g(a: str, b: str) -> str:");
    REJECTED("E0302", "return a", "fn g(a: str, b: str) -> str:");
    REJECTED("E0302", "if a.len > b.len:\n    return a\nreturn b", "fn g(a: str, b: str) -> str from a:");
    ACCEPTED("if a.len > b.len:\n    return a\nreturn b", "fn g(a: str, b: str) -> str from a, b:");
    REJECTED("E0320", "return a", "fn g(a: str, b: str) -> str from x:");
    // The caller believes the signature.
    const std::string pick = "fn pick(a: str, b: str) -> str from a:\n    return a\nfn f(xs: List<String>, ys: List<String>):";
    ACCEPTED("let p = pick(xs[0], ys[0])\neat(ys)\nprint(p)", pick);
    REJECTED("E0304", "let p = pick(xs[0], ys[0])\neat(xs)\nprint(p)", pick);
    REJECTED("E0302", "var n = List<String>.new()\nregion r:\n    n = make(inout r)\nprint(n.len)");
    REJECTED("E0302", "var n = List<String>.new()\nregion r:\n    let s = try risky(\"a{1}\" using r)\n    n.append(s)", "fn g() -> void ! Oops:");
    // Not even a hidden value may be looked at after the end.
    REJECTED("E0304", "let s = \"a{1}\"\nreturn s.trim()", "fn g() -> str:");
    REJECTED("E0304", "return \"a{1}\".trim()", "fn g() -> str:");
    REJECTED("E0304", "return s.trim()", "fn g(s: String) -> str:");
    REJECTED("E0304", "var n = 5\nvar a = [n]\nreturn inout a[0]", "fn g(xs: inout List<i64>) -> inout i64:");
}

void rule_3_exclusive_access() {
    const std::string head = "fn f(c: bool, b: inout Box, t: inout List<String>):";
    REJECTED("E0303", "both(inout t, inout t)", head);
    REJECTED("E0303", "grow(inout t[0], t[1])", head);
    REJECTED("E0303", "t[0].push(t[0])", head);
    REJECTED("E0303", "grow(inout b.name, b.name)", head);
    ACCEPTED("grow(inout b.name, b.items[0])", head); // different fields
    ACCEPTED("grow(inout t[0], t[1].copy())", head);
    ACCEPTED("t[0].push(\"x\")\nt.swap(0, 1)", head);
    REJECTED("E0303", "let v = t[0].trim()\ngrow(inout t[1], v)", head);
    CHECK_SAME(verified("fn two(a: inout i64, b: inout i64):\n    a += b\nfn f():\n    var n = 1\n    two(inout n, inout n)\n").codes, "E0303");
    CHECK_SAME(verified("fn two(a: inout i64, b: i64):\n    a += b\nfn f():\n    var n = 1\n    two(inout n, n)\n").codes, ""); // a number is copied
}

void rule_4_frozen_while_borrowed() {
    const std::string head = "fn f(c: bool, b: Box, t: List<String>):\n    var xs = t\n    var ys = List<String>.new()\n    var box = b";
    REJECTED("E0304", "let v = view xs[0]\nxs.append(\"a\")\nprint(v)", head);
    ACCEPTED("let v = view xs[0]\nprint(v)\nxs.append(\"a\")", head);
    ACCEPTED("let v = view ys\nxs.append(\"a\")\nprint(v.len)", head);
    REJECTED("E0304", "let v = xs[0].trim()\nxs.clear()\nprint(v)", head);
    REJECTED("E0304", "let v = xs.get(0)\nxs = []\nprint(v ?? \"\")", head);
    REJECTED("E0304", "let v = view xs[0]\neat(xs)\nprint(v)", head);
    REJECTED("E0304", "let v = view xs[0]\nlet zs = xs\nprint(v)\nprint(zs.len)", head);
    REJECTED("E0304", "let v = first(xs)\nkeep(inout xs, \"a\")\nprint(v)", head);
    ACCEPTED("let v = view box.items\nbox.name.push(\"a\")\nprint(v.len)", head); // different fields
    REJECTED("E0304", "let v = view box.items\nbox.items.append(\"a\")\nprint(v.len)", head);
    REJECTED("E0304", "let v = view box\nbox.name.push(\"a\")\nprint(v.n)", head);
    REJECTED("E0304", "let v = view box.items\nbox = Box.{ items: [], name: \"\", n: 1 }\nprint(v.len)", head);
    // A view inside another value.
    REJECTED("E0304", "let v = (xs[0].trim(), 1)\nxs.clear()\nlet (a, n) = v\nprint(a)", head);
    REJECTED("E0304", "var v: ?str = none\nif c:\n    v = xs[0]\nxs.clear()\nprint(v ?? \"\")", head);
    // Loops: the second round uses what the first one broke.
    REJECTED("E0304", "for x in xs:\n    xs.append(x.copy())", head);
    REJECTED("E0304", "for x in inout xs:\n    xs.append(\"a\")", head);
    ACCEPTED("for x in xs:\n    ys.append(x.copy())", head);
    ACCEPTED("for x in inout xs:\n    x.push(\"a\")", head);
    ACCEPTED("for x in xs:\n    if x == \"a\":\n        ys = [x.copy()]\n        break\nxs.clear()", head);
    ACCEPTED("for x in xs:\n    xs.append(x.copy())\n    break", head); // nothing looks at it after that
    REJECTED("E0304", "var v = xs[0].trim()\nwhile c:\n    print(v)\n    xs.append(\"a\")", head);
    REJECTED("E0304", "var v = xs[0].trim()\nwhile c:\n    print(v)\n    if xs.len > 5:\n        xs.clear()\n        continue\n    v = \"\"", head);
    REJECTED("E0304 E0303", "for w in xs[0].split():\n    xs[0].push(w)", head);
    CHECK_SAME(verified("fn f(m: inout Map<String, i64>):\n    for (k, n) in m:\n        m.add(\"a\", n)\n").codes, "E0304");
    // Something ends while a view of it is still used.
    REJECTED("E0304", "var v = \"\"\nif c:\n    let s = \"a{1}\"\n    v = s.as_str()\nprint(v)", head);
    REJECTED("E0304", "var v = \"\"\nfor i in 0..3:\n    let s = \"a{i}\"\n    print(v)\n    v = s.as_str()", head);
    REJECTED("E0304", "var v = \"\"\nv = \"a{1}\".trim()\nprint(v)", head);
    ACCEPTED("let v = \"a{1}\".trim()\nprint(v)", head);
    ACCEPTED("var k: i64 = 1\nvar p = inout k\nif c:\n    var m: i64 = 2\n    p = m\np += 1", head); // sets k
    REJECTED("E0304", "let a: [i64; 2] = [1, 2]\nvar v = view a\nif c:\n    let pair: [i64; 2] = [3, 4]\n    v = view pair\n    print(v[0])\nprint(v[0])", head);
    REJECTED("E0304", "var v: ?view [i64; 2] = none\nif c:\n    let pair: [i64; 2] = [3, 4]\n    v = view pair\nprint(v == none)", head);
    // `inout` results.
    REJECTED("E0304", "let p = slot(inout xs)\nxs.clear()\np.push(\"a\")", head);
    REJECTED("E0304", "let v = view xs[0]\nlet p = slot(inout xs)\np.push(\"a\")\nprint(v)", head);
    ACCEPTED("let p = slot(inout xs)\np.push(\"a\")\np.push(\"b\")\nprint(xs.len)", head);
    REJECTED("E0304", "let p = inout xs[0]\nlet q = inout xs[0]\np.push(\"a\")\nq.push(\"b\")", head);
    ACCEPTED("let p = inout xs\nlet q = inout p[0]\nq.push(\"a\")\np.append(\"b\")", head); // made from p
    REJECTED("E0304", "let p = inout xs\nlet q = inout p[0]\np.append(\"b\")\nq.push(\"a\")", head);
    // Views that depend on the path.
    REJECTED("E0304", "var v = view xs\nif c:\n    v = view ys\nprint(v.len)", head);
    ACCEPTED("var best = \"\"\nfor x in xs:\n    if x.len > best.len:\n        best = x\nprint(best)", head);
    REJECTED("E0304", "var best = \"\"\nfor x in xs:\n    if x.len > best.len:\n        best = x\nxs.clear()\nprint(best)", head);
    // match looks at a variable, and takes a new value apart.
    REJECTED("E0304", "var j = Job.Named(name = \"a{1}\")\nmatch j:\n    Named(n):\n        j = Job.Idle\n        print(n)\n    Idle:\n        print(0)", head);
    REJECTED("E0304", "match xs.get(0):\n    none -> print(0)\n    x:\n        xs.clear()\n        print(x)", head);
    ACCEPTED("match xs.pop():\n    none -> print(0)\n    x:\n        xs.clear()\n        print(x)", head);
    CHECK_SAME(verified("fn f(p: inout Pool<String>, h: Handle<String>):\n    match p.get(h):\n        none -> print(0)\n        s:\n            p.clear()\n            print(s)\n").codes, "E0304");
    CHECK_SAME(verified("fn f(m: inout Map<String, String>):\n    let a = m.get_mut(\"a\") ?? return\n    m.insert(\"b\", \"b\")\n    a.push(\"x\")\n").codes, "E0304");
}

void resets() {
    const std::string head = "fn f(c: bool):\n    region a:\n        region b:";
    const auto in = [](const std::string& lines) {
        std::string out = "        ";
        for (const char ch : lines) {
            out += ch;
            if (ch == '\n') out += "        ";
        }
        return out;
    };
    REJECTED("E0304", in("var xs = List<String>.new() using b\nb.reset()\nprint(xs.len)"), head);
    ACCEPTED(in("var xs = List<String>.new() using a\nb.reset()\nprint(xs.len)"), head);
    // The inner list may hold items of the outer region.
    REJECTED("E0304", in("var xs = List<String>.new() using b\nxs.append(\"a{1}\" using a)\na.reset()\nprint(xs.len)"), head);
    ACCEPTED(in("var xs = List<String>.new() using b\nb.reset()\nxs = [\"a\"]\nprint(xs.len)"), head);
    REJECTED("E0304", in("var xs = List<String>.new() using b\nfor i in 0..3:\n    xs.append(\"a\")\n    b.reset()"), head);
    ACCEPTED(in("for i in 0..3:\n    var xs = List<String>.new() using b\n    xs.append(\"a\")\n    b.reset()"), head);
    REJECTED("E0304", in("var xs = List<String>.new() using b\nlet v = view xs\nb.reset()\nprint(v.len)"), head);
    CHECK_SAME(verified("fn f(r: inout Region):\n    r.reset()\n").codes, "E0304");
    CHECK_SAME(verified("fn f(r: inout Region):\n    let q = inout r\n    q.reset()\n").codes, "E0304");
    // A region cannot be given away.
    CHECK_SAME(verified("fn f(r: Region):\n    print(1)\n").codes, "E0306");
    CHECK_SAME(verified("fn f():\n    region r:\n        let q = r\n").codes, "E0306");
    CHECK_SAME(verified("struct S:\n    r: Region\n").codes, "E0306");
}

// The programs of proofs/Needed.lean. Each one needs one of the new rules.
void needed_lean() {
    const std::string keep = "fn keep(names: inout List<String>, s: String):\n    names.append(s)\n";
    CHECK_SAME(verified(keep + "fn main():\n    region a:\n        var x = List<String>.new() using a\n        region b:\n"
                               "            let s = \"{1}\" using b\n            keep(inout x, s)\n        print(x.len)\n").codes, "E0302"); // flow
    CHECK_SAME(verified("fn both(a: inout List<String>, b: inout List<String>):\n    a.append(b.pop() ?? \"\")\n"
                        "fn main():\n    region a:\n        var x = List<String>.new() using a\n        region b:\n"
                        "            var y = List<String>.new() using b\n            y.append(\"{1}\" using b)\n"
                        "            both(inout x, inout y)\n        print(x.len)\n").codes, "E0302"); // oneDest
    CHECK_SAME(verified("fn clean(r: inout Region):\n    r.reset()\nfn main():\n    region a:\n        var x = List<String>.new() using a\n"
                        "        clean(inout a)\n        print(x.len)\n").codes, "E0304"); // ownerReset
    CHECK_SAME(verified("fn main():\n    region a:\n        region b:\n            var x = List<String>.new() using b\n"
                        "            x.append(\"{1}\" using a)\n            a.reset()\n            print(x.len)\n").codes, "E0304"); // deepReset
}

void messages() {
    // The example of plan section 2.5, word for word, and its suggestion works.
    const Result r = verified(check::read("sources/e0302.gijk"), "src/main.gijk");
    CHECK_SAME(r.shown, check::read("golden/e0302.txt"));
    CHECK_SAME(verified(r.fixed).shown, "");
    // The other suggestions work too.
    const std::string head = "fn f(c: bool, t: List<String>):\n    var xs = t\n    let mine = xs.copy()";
    for (const char* lines : {"let v = view xs[0]\nxs.append(\"a\")\nprint(v)", "for x in xs:\n    xs.append(x.copy())",
                              "let v = xs[0].trim()\neat(xs)\nprint(v)", "grow(inout xs[0], xs[1])", "grow(inout xs[0], view xs[1])",
                              "var n = List<String>.new()\nregion r:\n    let s = \"a{1}\" using r\n    n.append(s)",
                              "var n = List<String>.new()\nregion r:\n    n = List<String>.with_capacity(3) using r\nprint(n.len)",
                              "var n = List<String>.new()\nregion r:\n    var m = [\"a\"] using r\n    n.append(m.pop() ?? \"\")"}) {
        const Result wrong = verified(body(lines, head));
        CHECK(!wrong.codes.empty());
        CHECK_SAME(verified(wrong.fixed).shown, "");
    }
    for (const char* sig : {"fn g(s: String, t: String) -> String:\n    return s\n", "fn g(a: str, b: str) -> str from a:\n    if a.len > 1:\n        return a\n    return b\n",
                            "fn g(a: str, b: str):\n    return a\n", "struct S:\n    v: ?view String\n", "fn g(v: view List<str>):\n    print(v.len)\n"}) {
        const Result wrong = verified(sig);
        CHECK(!wrong.codes.empty());
        CHECK_SAME(verified(wrong.fixed).shown, "");
    }
}

// The memory rules rely on it: nothing changes through a view, whatever the code looks like.
void views_only_read() {
    const std::string head = "fn wild(xs: view List<String>, ns: view [i64], m: view Map<String, String>, b: view Box, j: view Job):";
    for (const char* lines : {"var v = xs\nv.append(\"a\")", "var v = view xs[0]\nv.push(\"a\")", "var v = view xs[0]\ngrow(inout v, \"a\")", "var v = xs\nv[0] = \"a\"",
                              "var v = xs\nv[0].push(\"a\")", "var v = xs\nfor x in inout v:\n    x.push(\"a\")", "for x in xs:\n    x.push(\"a\")",
                              "var v = xs\nlet p = inout v\np.append(\"a\")", "var v = xs[0..1]\nv[0].push(\"a\")", "var v = ns\nv[0] = 1", "var v = m\nv.insert(\"a\", \"b\")",
                              "var v = m\nprint(v.get_mut(\"a\") == none)", "var v = b\nv.n += 1", "var v = b\nv.items.append(\"a\")", "var v = b\ngrow(inout v.name, \"a\")",
                              "match j:\n    Named(name) -> name.push(\"a\")\n    Idle -> print(1)", "var o = xs.get(0)\nif o != none:\n    o.push(\"a\")",
                              "var o = xs.get(0) ?? return\no.push(\"a\")", "var (v, n) = (xs, 1)\nv.append(\"a\")\nprint(n)", "var v = ns\nhalf(inout v[1..])", "half(inout ns[1..])", "var v = xs\nv.clear()", "var v = xs\nprint(v.pop() ?? \"\")"})
        REJECTED("E0245", lines, head);
    ACCEPTED("half(inout ns[1..])", "fn f(ns: inout List<i64>):");
    ACCEPTED("half(inout ns[1..])", "fn f(ns: inout [i64]):");
    ACCEPTED("var v = xs\nprint(v.len)\nv = view b.items\nprint(v.len)", head); // looking at something else is fine
}

// The last check stops a compiler that made a mistake. Every program above went through it without a complaint.
void last_check() {
    using namespace hir;
    const std::string program = "fn eat(s: String):\n    print(s)\nfn f(c: bool):\n    var s = \"a{1}\"\n    if c:\n        eat(s)\n"
                                "    region r:\n        s = \"b{1}\" using r\n        print(s)\n";
    const auto sane = [&](Damage d) { return verified(program, "main.gijk", d).sane; };
    CHECK_SAME(sane([](Function&) {}), "");
    // A drop that is not decided, and one that is decided wrongly.
    CHECK(!sane([](Function& f) { for (Stmt& s : f.stmts) if (s.kind == StmtKind::Drop && s.drop == DropKind::Always) s.drop = DropKind::Unknown; }).empty());
    CHECK(!sane([](Function& f) { for (Stmt& s : f.stmts) if (s.kind == StmtKind::Drop && s.drop == DropKind::Always) s.drop = DropKind::Never; }).empty());
    CHECK(!sane([](Function& f) { for (Stmt& s : f.stmts) if (s.drop == DropKind::IfLive) s.drop = DropKind::Always; }).empty());
    CHECK(!sane([](Function& f) { for (LocalVar& l : f.locals) l.flag = false; }).empty());
    // A drop that is not there, so that the value outlives its region.
    CHECK(!sane([](Function& f) {
        for (auto& b : f.blocks) std::erase_if(b, [&](StmtIdx s) { return f.stmts[s].kind == StmtKind::Drop && f.locals[f.stmts[s].local].name == "s"; });
    }).empty());
    // A move where the variable is still needed.
    CHECK(!sane([](Function& f) { for (Expr& e : f.exprs) if (e.op == Op::AsStr) e.op = Op::Move; }).empty());
    // A change behind a view.
    CHECK_SAME(verified("fn f(xs: view List<String>):\n    var v = xs\n    print(v.len)\n", "main.gijk", [](Function& f) {
        for (Expr& e : f.exprs) if (e.op == Op::View) e.op = Op::Inout;
        Expr inner; inner.op = Op::Local;
        Expr read; read.op = Op::Copy; read.a = static_cast<ExprIdx>(f.exprs.size()); read.type = f.locals[0].type;
        f.exprs.push_back(inner);
        Expr behind; behind.op = Op::Deref; behind.a = static_cast<ExprIdx>(f.exprs.size());
        f.exprs.push_back(read);
        Expr change; change.op = Op::Inout; change.a = static_cast<ExprIdx>(f.exprs.size());
        f.exprs.push_back(behind);
        f.exprs.push_back(change);
    }).sane, "f: something changes behind a view");
    // Numbers that point nowhere.
    CHECK(!sane([](Function& f) { f.body = 9999; }).empty());
    CHECK(!sane([](Function& f) { f.exprs.back().a = 9999; }).empty());
    CHECK(!sane([](Function& f) { for (Expr& e : f.exprs) if (e.op == Op::Local) e.index = 9999; }).empty());
}

void fixes() {
    const auto fixed = [](const std::string& text) {
        const auto out = verify::fix("main.gijk", text, [](const std::string&) { return std::nullopt; }, nullptr);
        if (out) CHECK_SAME(verified(*out).shown, ""); // what it writes always passes
        return out.value_or("no");
    };
    const auto in = [&](const std::string& lines, const std::string& head) { return fixed(head + "\n    " + lines + "\n"); };
    const auto same = [&](const std::string& lines, const std::string& head, const std::string& want) { CHECK_SAME(in(lines, head), want + "\n"); };
    // One change of every kind.
    same("eat(xs)\n    print(xs.len)", "fn eat(xs: List<String>):\n    print(xs.len)\nfn f(xs: List<String>):",
         "fn eat(xs: List<String>):\n    print(xs.len)\nfn f(xs: List<String>):\n    eat(xs.copy())\n    print(xs.len)");
    same("let n = 1\n    n += 1\n    print(n)", "fn f():", "fn f():\n    var n = 1\n    n += 1\n    print(n)");
    same("var xs = [\"a\"]\n    grow(xs)", "fn grow(xs: inout List<String>):\n    xs.append(\"a\")\nfn f():",
         "fn grow(xs: inout List<String>):\n    xs.append(\"a\")\nfn f():\n    var xs = [\"a\"]\n    grow(inout xs)");
    same("return b", "fn f(a: String, b: String) -> String:", "fn f(a: String, b: String) -> String from b:\n    return b");
    same("var xs = List<String>.new()\n    region r:\n        let s = \"a{1}\" using r\n        xs.append(s)\n    print(xs.len)", "fn f():",
         "fn f():\n    var xs = List<String>.new()\n    region r:\n        let s = \"a{1}\"\n        xs.append(s)\n    print(xs.len)");
    // The copy is a value of its own, so `view` goes away, unless the type or a later view needs it.
    const std::string longer = "\n    xs.append(\"a\")\n    print(v)", f = "fn f(xs: inout List<String>):";
    same("let v = view xs[0]" + longer, f, f + "\n    let v = xs[0].copy()" + longer);
    same("let v: view String = view xs[0]" + longer, f, f + "\n    let v: view String = view xs[0].copy()" + longer);
    same("var v = view xs[0]" + longer + "\n    v = view xs[0]", f, f + "\n    var v = view xs[0].copy()" + longer + "\n    v = view xs[0]");
    // Several mistakes, and one that shows only after another is gone.
    same("let ys = xs\n    ys.append(\"a\")\n    print(xs.len)\n    print(ys.len)", "fn f(xs: List<String>):",
         "fn f(xs: List<String>):\n    var ys = xs.copy()\n    ys.append(\"a\")\n    print(xs.len)\n    print(ys.len)");
    // The outermost region is the only one that lives long enough. Between two, the programmer decides.
    const std::string two = "fn f():\n    region a:\n        region b:\n            var xs = List<String>.new() using $\n            region c:\n"
                            "                let s = \"a{1}\" using c\n                xs.append(s)\n            print(xs.len)\n";
    const auto with = [&](const std::string& r) { return std::string(two).replace(two.find('$'), 1, r); };
    CHECK(fixed(with("a")).find("let s = \"a{1}\" using a") != std::string::npos);
    CHECK_SAME(fixed(with("b")), "no");
    // Nothing to be sure about, or a change that is not on the list.
    CHECK_SAME(fixed("fn f():\n    print(nope)\n"), "no");
    CHECK_SAME(fixed("fn f(n: i64):\n    let n2 = 1\n    n2 += 1\n    print(nope)\n"), "no");
    CHECK_SAME(fixed("struct S:\n    v: view String\n"), "no");
    CHECK_SAME(fixed("fn f(\n"), "no");
}

} // namespace

int main() {
    lists_and_sets();
    rule_1_views_are_not_stored();
    rule_2_values_stay_in_their_region();
    from_on_signatures();
    rule_3_exclusive_access();
    rule_4_frozen_while_borrowed();
    resets();
    needed_lean();
    messages();
    views_only_read();
    last_check();
    fixes();
    return check::result();
}
