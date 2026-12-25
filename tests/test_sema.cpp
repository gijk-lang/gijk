// Names and types: programs that must be accepted, and one that must be rejected for every message.
#include "core/diag.hpp"
#include "core/interner.hpp"
#include "sema/checker.hpp"

#include "check.hpp"

#include <map>
#include <random>
#include <set>
#include <vector>

using namespace gijk;

namespace {

using Files = std::map<std::string, std::string>;

struct Checked {
    std::string codes;  // of all messages, with a space between
    std::string shown;  // as in the terminal
    std::string fixed;  // the main file after all fixes of the first message
    std::string locals; // of the first function in the main file: "x: i64, y: str"
};

Checked checked(const std::string& text, const Files& files = {}, bool needs_main = false, const HeaderReader& headers = nullptr) {
    SourceManager sources;
    DiagnosticEngine diag(sources);
    Interner names;
    const FileId main = *sources.add("main.gijk", text);
    const Program p = analyze(sources, main, names, diag, [&](const std::string& path) -> std::optional<std::string> {
        const auto it = files.find(path);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    }, needs_main, headers);
    Checked out;
    for (const Diagnostic& d : diag.all()) out.codes += (out.codes.empty() ? "" : " ") + std::string(d.info().code);
    out.shown = diag.render_terminal();
    if (!diag.all().empty())
        if (const auto fixed = apply_fixes(text, diag.all()[0].fixes())) out.fixed = *fixed;
    for (const FnDecl& f : p.functions) {
        if (f.module != 0) continue;
        for (const Local& l : f.locals)
            out.locals += (out.locals.empty() ? "" : ", ") + std::string(names.text(l.name)) + ": " + type_name(p, names, l.type);
        break;
    }
    return out;
}

// The lines of a function f, indented.
std::string body(const std::string& lines) {
    std::string out = "fn f():\n    ";
    for (const char c : lines) {
        out += c;
        if (c == '\n') out += "    ";
    }
    return out + "\n";
}

void accepted() {
    for (const char* file : {"sema/tour.gijk", "sema/word_count_untyped.gijk", "syntax/accept/plan_word_count.gijk"})
        CHECK_SAME(checked(check::read(file), {}, true).shown, "");
    // Declarations in any order, with { } blocks.
    CHECK_SAME(checked("fn a() -> i64 {\n    return b() + N\n}\nlet N: i64 = 2 * M\nfn b() -> i64 {\n    return a()\n}\nlet M = 21\n").shown, "");
}

void inferred_types() {
    const auto types = [](const std::string& lines) {
        const Checked c = checked(body(lines));
        return c.shown.empty() ? c.locals : c.shown;
    };
    CHECK_SAME(types("let a = 1\nlet b = 2.5\nlet c = \"x\"\nlet d = \"{a}\"\nlet e = true"), "a: i64, b: f64, c: str, d: String, e: bool");
    // A literal takes the type its context needs, also when the context comes later.
    CHECK_SAME(types("let a = 1\nlet b: u8 = a\nlet c: f32 = 3"), "a: u8, b: u8, c: f32");
    CHECK_SAME(types("var t = 0\nfor x in [u8(1)]:\n    t += x"), "t: u8, x: u8");
    CHECK_SAME(types("let a = [1, 2]\nlet b = [\"x\"]\nlet c = [[1.5]]"), "a: List<i64>, b: List<String>, c: List<List<f64>>");
    CHECK_SAME(types("var a = []\na.append(u16(1))"), "a: List<u16>");
    CHECK_SAME(types("var a = none\na = 5"), "a: ?i64");
    CHECK_SAME(types("var m = Map.new()\nm.insert(\"a\", 1)\nlet n = m.get(\"a\") ?? 0"), "m: Map<String, i64>, n: i64");
    CHECK_SAME(types("let a: [i32; 2] = [1, 2]\nlet b = view a[0..1]\nlet (c, d) = (1, \"x\")"),
               "a: [i32; 2], b: view [i32], c: i64, d: str");
    CHECK_SAME(types("for i in 0..3:\n    print(i)"), "i: i64");
    CHECK_SAME(types("let xs = [1]\nfor i in 0..xs.len:\n    print(xs[i])"), "xs: List<i64>, i: usize");
    CHECK_SAME(types("let a = match 3:\n    1 -> \"one\"\n    _ -> \"many\""), "a: str");

    // A text becomes the number that is asked for.
    CHECK_SAME(types("let a = \"1\".parse<u8>() catch 0\nvar b: f32 = 0\nb = \"2.5\".parse() catch 1\nlet c = 2.5.fixed(1)"), "a: u8, b: f32, c: String");
    CHECK_SAME(checked(body("let a = \"1\".parse() catch 0")).locals, "a: i64");
    // The calls decide the types of private functions.
    CHECK_SAME(checked("fn f(a, b, c):\n    return b\npub fn g():\n    let n = f([1], \"x\", 2.5)\n").locals, "a: view List<i64>, b: str, c: f64");
    CHECK_SAME(checked("fn f(a):\n    let b = a * 2\n    return b\npub fn g() -> u8:\n    return f(4)\n").locals, "a: u8, b: u8");
    CHECK_SAME(checked("fn f(n):\n    if n < 2:\n        return n\n    return f(n - 1) + f(n - 2)\npub fn g() -> i32:\n    return f(9)\n").locals, "n: i32");
}

void smart_casts() {
    const auto codes = [](const std::string& lines) {
        return checked("fn g(x: ?i64, y: ?i64) -> i64:\n    " + lines + "\n").codes;
    };
    CHECK_SAME(codes("if x != none:\n        return x\n    return 0"), "");
    CHECK_SAME(codes("if x == none:\n        return 0\n    return x"), "");
    CHECK_SAME(codes("if x == none or y == none:\n        return 0\n    return x + y"), "");
    CHECK_SAME(codes("if x != none and x > 3:\n        return x\n    return 0"), "");
    CHECK_SAME(codes("if not (x == none):\n        return x\n    return 0"), "");
    CHECK_SAME(codes("return x"), "E0212");
    CHECK_SAME(codes("if x != none or y != none:\n        return x\n    return 0"), "E0212");
    CHECK_SAME(codes("if x == none:\n        print(0)\n    return x"), "E0212");
    CHECK_SAME(codes("var z = x\n    if z != none:\n        z = none\n        return z\n    return 0"), "E0212");
    CHECK_SAME(codes("var z = x\n    if z == none:\n        return 0\n    while z > 0:\n        z = y\n    return 0"), "E0212");
}

struct Rejected {
    const char* code;
    const char* text;    // whole file, or the lines of a function when it starts with "| "
    bool fix_helps = false; // the program is accepted after the suggested fix
};

const Rejected kRejected[] = {
    {"E0201", "| print(foo)"},
    {"E0202", "| let count = 1\nprint(cuont)", true},
    {"E0203", "| let xs = [1]\nprint(len(xs))"},
    {"E0204", "| let a = 1\nlet a = 2"},
    {"E0204", "fn a():\n    return\nfn a():\n    return\n"},
    {"E0204", "enum E:\n    A\n    A\n"},
    {"E0205", "| parallel:\n    print(1)"},
    {"E0205", "contract C:\n    fn f(self: view C)\n"},
    {"E0205", "| let a = |x| x"},
    {"E0205", "@receipt\nfn a():\n    return\n"},
    {"E0205", "| let a = Mutex<i64>.new()"},
    {"E0205", "| var a = List<i64>.new()\na.sort_by(1)"},
    {"E0205", "import std.process\n\nfn a():\n    let b = process.env(\"x\")\n"},
    {"E0223", "| let a = \"x\".upper(1)"},
    {"E0230", "struct P:\n    x: i64\nfn f(xs: inout List<P>):\n    xs.sort()\n"},
    {"E0230", "| var a = [true, false]\na.sort()"},
    {"E0230", "| let a = [1].join(\", \")"},
    {"E0243", "| let a = [2, 1]\na.sort()", true},
    {"E0243", "| let a = [2, 1]\na.reverse()", true},
    {"E0210", "| let a = [1].contains(\"x\")"},
    {"E0283", "struct P:\n    x: i64\nfn f(xs: view List<P>, p: view P) -> bool:\n    return xs.contains(p.copy())\n"},
    {"E0260", "fn f(s: view Set<f64>):\n    return\n"},
    {"E0260", "| var s = Set.new()\nlet a = s.insert(1.5)"},
    {"E0210", "fn f(a: view Set<i64>, b: view Set<u8>) -> usize:\n    return a.union(b).len\n"},
    {"E0243", "| let s = Set<i64>.new()\nlet a = s.insert(1)", true},
    {"E0297", "| let s = Set<i64>.new()\nlet a = s[0]"},
    {"E0297", "| let a = \"a b\".split()[0]"},
    {"E0290", "| let a = str(3)"},
    {"E0203", "| let a = input(\"name\")"},
    {"E0206", "import nothing.here\n"},
    {"E0207", "import std.http\n"},
    {"E0209", "@fast\nfn a():\n    return\n"},
    {"E0210", "| let a: bool = \"x\""},
    {"E0210", "| let a: [i64; 3] = [1, 2]"},
    {"E0210", "| let a = i64(\"12\")"},
    {"E0210", "| let a = \"12\".parse<bool>() catch true"},
    {"E0210", "| let a = \"12\".parse<String>() catch \"\""},
    {"E0210", "fn f<T>(t: str) -> T ! NumberError:\n    return try t.parse<T>()\n"},
    {"E0210", "| let a = 1.5.fixed(\"2\")"},
    {"E0211", "| let a = u8(1)\nlet b: i64 = a", true},
    {"E0211", "| let xs = [1]\nlet n: i64 = xs.len", true},
    {"E0211", "| let a = 1\nlet b = a * 2.5"},
    {"E0212", "| let a: ?i64 = 1\nlet b: i64 = a"},
    {"E0213", "fn f(a: str) -> String:\n    return a\n", true},
    {"E0213", "fn f(a: view List<i64>) -> List<i64>:\n    return a\n", true},
    {"E0214", "enum E:\n    A\nfn g() -> i64 ! E:\n    return 1\nfn f() -> void ! E:\n    print(g())\n", true},
    {"E0215", "enum E:\n    A\nfn g() -> i64 ! E:\n    return 1\npub fn f():\n    print(try g())\n"},
    {"E0216", "enum E:\n    A\nfn g() -> i64 ! Error:\n    return 1\nfn f() -> void ! E:\n    print(try g())\n"}, // never back
    {"E0216", "enum E:\n    A\nenum F:\n    B\nfn g() -> i64 ! E:\n    return 1\nfn f() -> void ! F:\n    print(try g())\n"},
    {"E0217", "| print(try 1)"},
    {"E0218", "| print(1 ?? 2)"},
    {"E0219", "| let a = []"},
    {"E0219", "| let a = none"},
    {"E0330", "@export_c\npub fn f(a: String):\n    print(a)\n"},
    {"E0330", "@export_c\npub fn f(a: view List<i64>):\n    print(a.len)\n"},
    {"E0330", "@export_c\npub fn f(a: inout List<i64>):\n    a.clear()\n"},
    {"E0330", "@export_c\npub fn f(a: view [String]):\n    print(a.len)\n"},
    {"E0330", "@export_c\npub fn f(a: ?i64):\n    print(1)\n"},
    {"E0330", "@export_c\npub fn f(a: (i64, i64)):\n    print(1)\n"},
    {"E0330", "@export_c\npub fn f(a: [i64; 2]):\n    print(1)\n"},
    {"E0330", "@export_c\npub fn f(a: inout Region):\n    print(1)\n"},
    {"E0330", "@export_c\npub fn f(a: inout Handle<i64>):\n    print(1)\n"},
    {"E0330", "@export_c\npub fn f(a: view Map<i64, i64>):\n    print(1)\n"},
    {"E0330", "struct S:\n    a: i64\n    b: String\n@export_c\npub fn f(a: view S):\n    print(1)\n"},
    {"E0330", "struct S:\n    a: i64\n    b: ?i64\n@export_c\npub fn f(a: S):\n    print(1)\n"},
    {"E0330", "struct S:\n    a: i64\n    fn drop(self: inout S):\n        print(1)\n@export_c\npub fn f(a: view S):\n    print(1)\n"},
    {"E0330", "enum E:\n    A(x: i64)\n    B\n@export_c\npub fn f(a: E):\n    print(1)\n"},
    {"E0330", "@export_c\npub fn f() -> [i64; 2]:\n    return [1, 2]\n"},
    {"E0330", "struct S:\n    a: i64\n@export_c\npub fn f(a: view S) -> view S:\n    return a\n"},
    {"E0330", "@export_c\npub fn f() -> List<String>:\n    return [\"a{1}\"]\n"},
    {"E0330", "@export_c\npub fn f() -> (i64, i64):\n    return (1, 2)\n"},
    {"E0330", "enum E:\n    A\n@export_c\npub fn f() -> ?i64 ! E:\n    return none\n"},
    {"E0331", "@export_c\nfn f():\n    print(1)\n", true},
    {"E0332", "@export_c\npub fn f<T>(a: view [T]) -> usize:\n    return a.len\n"},
    {"E0333", "@export_c\npub fn malloc(n: usize):\n    print(n)\n"},
    {"E0333", "@export_c\npub fn class():\n    print(1)\n"},
    {"E0333", "@export_c\npub fn my_type_t():\n    print(1)\n"},
    {"E0333", "@export_c\npub fn _start():\n    print(1)\n"},
    {"E0333", "@export_c\npub fn gijk_set_trap_hook():\n    print(1)\n"},
    {"E0335", "@test\nstruct S:\n    a: i64\n"},
    {"E0335", "@test(1)\nfn f():\n    return\n"},
    {"E0344", "@test\nfn f(x: i64):\n    print(x)\n"},
    {"E0344", "@test\nfn f<T>():\n    return\n"},
    {"E0344", "@test\nfn f() -> i64:\n    return 1\n"},
    {"E0344", "@test\nfn f():\n    return 1\n"},
    {"E0210", "import std.test\nfn f():\n    test.equal(1, \"1\")\n"},
    {"E0283", "import std.test\nfn f():\n    test.equal([1], [1])\n"},
    {"E0210", "import std.test\nfn f():\n    test.is_true(1)\n"},
    {"E0211", "import std.test\nfn f(n: i64):\n    test.near(n, 1.0, 1.0)\n"},
    {"E0223", "import std.test\nfn f():\n    test.near(1.0, 2.0)\n"},
    {"E0335", "@export_c\nstruct S:\n    a: i64\n"},
    {"E0129", "struct S:\n    a: i64\n    @export_c\n    pub fn f(self) -> i64:\n        return self.a\n"},
    {"E0335", "@export_c\n@export_c\npub fn f():\n    print(1)\n"},
    {"E0335", "@export_c(1)\npub fn f():\n    print(1)\n"},
    {"E0220", "pub fn f(a):\n    print(a)\n"},
    {"E0221", "fn f(a):\n    print(a)\n"},
    {"E0222", "fn f(a):\n    print(a)\npub fn g():\n    f(true)\n    f(\"x\")\n"},
    {"E0223", "fn f(a: i64):\n    print(a)\npub fn g():\n    f(1, 2)\n"},
    {"E0223", "enum E:\n    A(x: i64)\nfn f() -> E:\n    return E.A\n"},
    {"E0224", "fn f(a: i64):\n    print(a)\npub fn g():\n    f(b = 1)\n"},
    {"E0225", "| let a = 1\na()"},
    {"E0226", "| let a = \"x\"\na.shout()"},
    {"E0227", "| print(\"x\".len())", true},
    {"E0228", "| print(\"x\".trim)", true},
    {"E0229", "struct S:\n    a: i64\n    fn g(self) -> i64:\n        return 1\nfn f() -> i64:\n    return S.g()\n"},
    {"E0230", "| print(true + false)"},
    {"E0231", "| print(\"a\" + \"b\")"},
    {"E0232", "| if 1:\n    print(1)"},
    {"E0234", "struct S:\n    a: i64\nfn f() -> S:\n    return .{}\n"},
    {"E0235", "struct S:\n    a: i64\nfn f() -> S:\n    return .{ a: 1, a: 2 }\n"},
    {"E0236", "| let a = .{ x: 1 }"},
    {"E0237", "enum E:\n    A\nfn f() -> E:\n    return E.B\n"},
    {"E0238", "| region r:\n    print(r)"},
    {"E0239", "enum E:\n    A\n    B\nfn f(e: E):\n    match e:\n        A -> print(1)\n"},
    {"E0239", "fn f(e: ?i64):\n    match e:\n        none -> print(1)\n"},
    {"E0239", "fn f(e: i64):\n    match e:\n        1 -> print(1)\n"},
    {"E0239", "enum E:\n    A\n    B\nfn f(e: E):\n    match e:\n        A -> print(1)\n        B if 1 > 2 -> print(2)\n"},
    {"E0240", "fn f(e: bool):\n    match e:\n        _ -> print(1)\n        true -> print(2)\n"},
    {"E0241", "fn f(e: bool):\n    match e:\n        1 -> print(1)\n        _ -> print(2)\n"},
    {"E0243", "| let a = 1\na = 2", true},
    {"E0243", "| let a = [1]\na.append(2)", true},
    {"E0244", "fn f(a: i64):\n    a = 2\n"},
    {"E0245", "fn f(a: view List<i64>):\n    a.append(2)\n"},
    {"E0246", "| 1 = 2"},
    {"E0247", "fn g(a: inout i64):\n    a = 1\nfn f():\n    var x = 0\n    g(x)\n", true},
    {"E0248", "fn g(a: i64):\n    print(a)\nfn f():\n    var x = 0\n    g(inout x)\n", true},
    {"E0249", "fn f(a: i64) -> i64:\n    if a > 1:\n        return 1\n"},
    {"E0250", "pub fn f():\n    return 1\n"},
    {"E0251", "pub fn f() -> i64:\n    return\n"},
    {"E0252", "| break"},
    {"E0253", "| 1 + 2"},
    {"E0255", "| let a: u8 = 256"},
    {"E0255", "| let a: i8 = -129"},
    {"E0255", "| let a = 99999999999999999999"},
    {"E0256", "| let a = 0x_"},
    {"E0257", "| let a = \"\\q\""},
    {"E0258", "| for x in true:\n    print(x)"},
    {"E0259", "| for x in 5:\n    print(x)"},
    {"E0260", "| let a = Map<f64, i64>.new()"},
    {"E0261", "let A = [1]\n"},
    {"E0262", "let A = 1 / 0\n"},
    {"E0262", "let A: u64 = 18446744073709551615 + 1\n"},
    {"E0263", "let A = B\nlet B = A\n"},
    {"E0264", "struct S:\n    a: ?S\n"},
    {"E0264", "struct S:\n    a: T\nstruct T:\n    b: [S; 2]\n"},
    {"E0265", "fn f(a: view List):\n    return\n"},
    {"E0266", "fn f(a: [i64]):\n    return\n", true},
    {"E0267", "fn f(a: i64 ! str):\n    return\n"},
    {"E0268", "fn f(a: Bananas):\n    return\n"},
    {"E0269", "struct S:\n    a: i64\nfn f():\n    let a = S\n"},
    {"E0270", "import std.fs\nfn f():\n    fs.bananas()\n"},
    {"E0271", "enum E:\n    A\nfn g() -> i64 ! E:\n    return 1\nfn f():\n    let a = g() catch:\n        print(1)\n"},
    {"E0274", "pub fn main() -> i64:\n    return 1\n"},
    {"E0275", "struct S:\n    a: i64\n    fn drop(self: view S):\n        return\n"},
    {"E0276", "struct S:\n    a: i64\n    fn drop(self: inout S):\n        return\nfn f(s: view S):\n    let t = s.copy()\n"},
    {"E0277", "fn f() -> str ! str:\n    return \"x\"\n"},
    {"E0278", "| let (a, b) = (1, 2, 3)"},
    {"E0280", "| let a = print(1)"},
    {"E0281", "| let a"},
    {"E0282", "| let a = \"abc\"[0]"},
    {"E0283", "| print([1] == [1])"},
    {"E0284", "| region r:\n    let a = 1 using r"},
    {"E0285", "| let a = List<i64>.new() using 5"},
    {"E0286", "struct S:\n    a: i64\n    fn drop(self: inout S):\n        return\nfn f(s: inout S):\n    s.drop()\n"},
    {"E0287", "struct S:\n    a: i64\n    fn g() -> i64:\n        return 1\nfn f(s: view S) -> i64:\n    return s.g()\n"},
    {"E0289", "| let a = 0..3"},
    {"E0290", "struct S:\n    a: i64\nfn f() -> S:\n    return S(1)\n"},
    {"E0291", "enum E:\n    A(x: i64)\n    B(x: i64)\nfn f(e: E):\n    match e:\n        A(x), B(y) -> print(1)\n"},
    {"E0292", "fn f(m: view Map<String, i64>):\n    for k in m:\n        print(1)\n"},
    {"E0293", "| let a = 1\nprint(a == none)"},
    {"E0294", "fn f(a: ?str):\n    print(a.len)\n"},
    {"E0295", "| let a = 1\nprint(a.b)"},
    {"E0296", "fn f(m: view Map<String, i64>):\n    print(m[\"a\"])\n"},
    {"E0297", "| let a = 1\nprint(a[0])"},
    {"E0298", "enum E:\n    A\nfn f() -> E:\n    return E.{ a: 1 }\n"},
    {"E0299", "| let a = u8(1)\nprint(-a)"},
};

void rejected() {
    std::set<std::string> tested;
    for (const Rejected& r : kRejected) {
        const std::string text = std::string_view(r.text).starts_with("| ") ? body(r.text + 2) : r.text;
        const Checked c = checked(text);
        if (c.codes != r.code) std::printf("in:\n%s%s", text.c_str(), c.shown.c_str());
        CHECK_SAME(c.codes, r.code);
        if (r.fix_helps) CHECK_SAME(checked(c.fixed).shown, "");
        tested.insert(r.code);
    }
    CHECK_SAME(checked("fn a():\n    return\n", {}, true).codes, "E0272");
    CHECK_SAME(checked("fn main():\n    return\n", {}, true).codes, "E0273");
    tested.insert({"E0272", "E0273", "E0208", "E0334"}); // see modules()
    tested.insert({"E0336", "E0337", "E0338", "E0339"}); // see c_headers(), also E034x
    for (const CodeInfo& m : kMessages)
        if ((m.code.starts_with("E02") || m.code.starts_with("E033")) && !tested.contains(std::string(m.code))) {
            std::printf("no test for %.*s\n", static_cast<int>(m.code.size()), m.code.data());
            CHECK(false);
        }
}

void modules() {
    const Files files{{"shapes.gijk", "import tools.math\n"
                                      "pub struct Box:\n    pub w: i64\n    h: i64\n"
                                      "    pub fn new(w: i64) -> Box:\n        return .{ w: w, h: math.twice(w) }\n"
                                      "    pub fn area(self) -> i64:\n        return self.w * self.h\n"
                                      "pub enum Kind:\n    Small\n    Big(n: i64)\n"
                                      "pub let SIZE = 4\n"
                                      "fn hidden() -> i64:\n    return 1\n"},
                      {"tools/math.gijk", "import shapes\npub fn twice(n: i64) -> i64:\n    return n * 2\n"}};
    const auto codes = [&](const std::string& lines) { return checked("import shapes\n" + body(lines), files).codes; };
    CHECK_SAME(codes("let b = shapes.Box.new(shapes.SIZE)\nprint(b.area() + b.w)"), "");
    CHECK_SAME(codes("let k = shapes.Kind.Big(1)\nmatch k:\n    Small -> print(1)\n    shapes.Kind.Big(n) -> print(n)"), "");
    CHECK_SAME(codes("print(shapes.hidden())"), "E0208");
    CHECK_SAME(codes("print(shapes.Box.new(1).h)"), "E0208");
    CHECK_SAME(codes("let b = shapes.Box.{ w: 1, h: 2 }"), "E0208");
    CHECK_SAME(codes("print(shapes.SIZES)"), "E0202");
    // All exports of a program share the names of C.
    CHECK_SAME(checked("import shapes\n@export_c\npub fn twice(n: i64) -> i64:\n    return n\n", {{"shapes.gijk", "@export_c\npub fn twice(n: i64) -> i64:\n    return n\n"}}).codes, "E0334");
    CHECK_SAME(checked("import tools.math\nfn f():\n    print(math.twice(2))\n", files).codes, "");
}

// What src/cimport would find in a header.
CHeader header(const std::string& name, const std::string&) {
    CHeader h;
    h.file = name;
    if (name != "h.h") {
        h.error = "clang does not find it";
        return h;
    }
    h.functions["add"] = {{{"a", "c_int"}, {"b", "c_int"}}, "c_int", ""};
    h.functions["send"] = {{{"p", "rawptr"}, {"text", "c_str"}}, "", ""};
    h.functions["name"] = {{}, "c_str", ""};
    h.functions["open"] = {{}, "rawptr", ""};
    h.functions["turn"] = {{{"p", "pair"}, {"m", "mode"}}, "pair", ""};
    h.functions["many"] = {{}, "", "it takes any number of values"};
    h.structs = {{"pair", "struct pair", {{"x", "f64"}, {"p", "rawptr"}}, {"x", "p"}}};
    h.constants = {{"LIMIT", "c_int", "16"}, {"TITLE", "str", "\"x\""}};
    h.aliases = {{"mode", "c_int"}, {"size", "u64"}};
    h.skipped = {{"either", "Gijk has no unions"}};
    return h;
}

// Stage 3: @c_import, @trusted, rawptr and c_str.
void c_headers() {
    const std::string block = "@c_import(\"h.h\")\nextern \"C\":\n    fn add(a: c_int, b: c_int) -> c_int\n    fn send(p: rawptr, text: c_str)\n    fn name() -> c_str\n"
                              "    fn open() -> rawptr\n    fn turn(p: pair, m: mode) -> pair\n\n";
    const auto codes = [&](const std::string& text) {
        const Checked c = checked(text, {}, false, header);
        return c.codes;
    };
    const auto trusted = [&](const std::string& lines) { return codes(block + "// Why.\n@trusted\n" + body(lines)); };
    // Must pass.
    CHECK_SAME(trusted("print(add(1, LIMIT))"), "");
    CHECK_SAME(trusted("var xs = [1, 2]\nsend(rawptr(inout xs), \"a\")\nsend(rawptr(view xs), name())\nsend(rawptr.null(), \"{xs.len}\")"), "");
    CHECK_SAME(trusted("let p = turn(pair.{ x: 1.5 }, 3)\nprint(p.x)\nprint(p.p.is_null())"), "");
    CHECK_SAME(trusted("print(name().text() ?? \"-\")\nprint(TITLE)\nprint(open().copy_bytes(2))\nlet s = size(3)\nprint(s)"), "");
    // Types and constants of the header are for everybody in the file.
    CHECK_SAME(codes(block + "fn f(p: pair) -> mode:\n    print(p.x)\n    return LIMIT\n"), "");
    CHECK_SAME(codes(block + "struct pair:\n    a: str\nfn f(p: pair):\n    print(p.a)\n"), "E0340"); // the own name wins, so the line is wrong
    CHECK_SAME(codes("@trusted\nfn a():\n    return\n"), "");

    // Must be rejected.
    CHECK_SAME(codes(block + body("print(add(1, 2))")), "E0342");
    CHECK_SAME(codes(block + body("let xs = [1]\nlet p = rawptr(view xs)\nprint(p.is_null())")), "E0342");
    CHECK_SAME(codes(block + "fn f(p: rawptr):\n    print(p.text())\n"), "E0342");
    CHECK_SAME(codes(block + "fn f(p: rawptr):\n    print(p.copy_bytes(1))\n"), "E0342");
    CHECK_SAME(trusted("let f = |x: c_int| add(x, 1)"), "E0205");
    CHECK_SAME(trusted("print(add(1.5, 2))"), "E0211");
    CHECK_SAME(trusted("print(add(u8(1), 2))"), "E0211");
    CHECK_SAME(trusted("let xs = [\"a\"]\nsend(rawptr(view xs), \"\")"), "E0343");
    CHECK_SAME(trusted("let xs = [1]\nsend(rawptr(xs), \"\")"), "E0343");
    CHECK_SAME(trusted("let xs = [1]\nsend(xs, \"\")"), "E0210");
    CHECK_SAME(trusted("let t: view str = name()"), "E0210");
    CHECK_SAME(codes("@c_import(\"h.h\")\nextern \"C\":\n    fn add(a: i64, b: c_int) -> c_int\n"), "E0340");
    CHECK_SAME(codes("@c_import(\"h.h\")\nextern \"C\":\n    fn add(a: c_int) -> c_int\n"), "E0340");
    CHECK_SAME(codes("@c_import(\"h.h\")\nextern \"C\":\n    fn open() -> c_str\n"), "E0340");
    CHECK_SAME(codes("@c_import(\"h.h\")\nextern \"C\":\n    fn open()\n"), "E0340");
    CHECK_SAME(codes("@c_import(\"h.h\")\nextern \"C\":\n    fn name() -> c_str\n@trusted\nfn f():\n    print(add(1, 2))\n"), "E0341");
    CHECK_SAME(codes("@c_import(\"h.h\")\nextern \"C\":\n    fn plus(a: c_int) -> c_int\n"), "E0339");
    CHECK_SAME(codes("@c_import(\"h.h\")\nextern \"C\":\n    fn many()\n"), "E0339");
    CHECK_SAME(codes(block + "fn f(a: view either):\n    return\n"), "E0339");
    CHECK_SAME(codes("@c_import(\"other.h\")\nextern \"C\":\n    fn add(a: c_int) -> c_int\n"), "E0338");
    CHECK_SAME(codes("extern \"C\":\n    fn add(a: c_int, b: c_int) -> c_int\n"), "E0337");
    CHECK_SAME(codes("@c_import(\"h.h\")\nextern \"Rust\":\n    fn name() -> c_str\n"), "E0337");
    CHECK_SAME(codes("@c_import\nextern \"C\":\n    fn name() -> c_str\n"), "E0336");
    CHECK_SAME(codes("@c_import(1)\nextern \"C\":\n    fn name() -> c_str\n"), "E0336");
    CHECK_SAME(codes("@c_import(\"h.h\")\nfn f():\n    return\n"), "E0335");
    CHECK_SAME(codes("@trusted\nstruct S:\n    a: i64\n"), "E0335");
    CHECK_SAME(codes("@trusted\n@trusted\nfn f():\n    return\n"), "E0335");
    CHECK_SAME(codes("@trusted(1)\nfn f():\n    return\n"), "E0335");
    CHECK_SAME(codes("@c_import(\"h.h\", sandbox = true)\nextern \"C\":\n    fn name() -> c_str\n"), "E0205"); // step 5.1

    // The fix of a wrong line is the line of the header.
    const Checked wrong = checked("@c_import(\"h.h\")\nextern \"C\":\n    fn add(x: i64) -> c_int\n", {}, false, header);
    CHECK_SAME(wrong.fixed, "@c_import(\"h.h\")\nextern \"C\":\n    fn add(a: c_int, b: c_int) -> c_int\n");
}

// The message must say where the needed type comes from.
void messages() {
    CHECK_SAME(checked("fn area(width: i64) -> i64:\n    return width\n\npub fn main():\n    let name = \"Ada\"\n    print(area(name))\n").shown,
               "error[E0210]: expected `i64`, but this is `str`\n"
               "  --> main.gijk:6:16\n"
               "   |\n"
               " 1 | fn area(width: i64) -> i64:\n"
               "   |                --- note: `i64` is needed because of this\n"
               " 5 |     let name = \"Ada\"\n"
               "   |                ----- note: it became `str` here\n"
               " 6 |     print(area(name))\n"
               "   |                ^^^^ this is `str`\n"
               "   = help: change one of the two places so that both have the same type\n");
    CHECK_SAME(checked("fn show(a, b):\n    print(\"{a} {b}\")\n\npub fn main():\n    show(1, true)\n    show(\"x\", true)\n").shown,
               "error[E0222]: this call gives `str` for `a`, but an earlier call gives `i64`\n"
               "  --> main.gijk:6:10\n"
               "   |\n"
               " 5 |     show(1, true)\n"
               "   |          - note: the first call decides that `a` is `i64`\n"
               " 6 |     show(\"x\", true)\n"
               "   |          ^^^ this is `str`\n"
               "   = help: write the types you want: `fn show(a: i64, b: bool):`\n");
}

// Broken programs must give messages, not crashes.
void random_programs() {
    const std::string text = check::read("sema/tour.gijk");
    std::vector<std::string> words;
    for (std::size_t i = 0; i < text.size();) {
        std::size_t end = i + 1;
        if (std::isalnum(static_cast<unsigned char>(text[i])))
            while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_')) ++end;
        words.push_back(text.substr(i, end - i));
        i = end;
    }
    std::mt19937 random(7);
    const auto pick = [&] { return random() % words.size(); };
    std::size_t parsed = 0;
    for (int round = 0; round < 1500; ++round) {
        std::vector<std::string> changed = words;
        for (int i = 0; i < 2; ++i) { // two words become other words of the file
            const std::size_t at = pick();
            if (words[at] == " " || words[at] == "\n") continue;
            std::size_t from = pick();
            while (std::isalnum(static_cast<unsigned char>(words[at][0])) != std::isalnum(static_cast<unsigned char>(words[from][0]))) from = pick();
            if (words[from] != "\n" && words[from] != " ") changed[at] = words[from];
        }
        std::string all;
        for (const std::string& w : changed) all += w;
        const Checked c = checked(all);
        if (c.codes.find("E00") == std::string::npos && c.codes.find("E01") == std::string::npos) ++parsed;
    }
    CHECK(parsed > 400); // most of them must get past the parser, or this tests nothing
}

} // namespace

int main() {
    accepted();
    inferred_types();
    smart_casts();
    rejected();
    modules();
    c_headers();
    messages();
    random_programs();
    return check::result();
}
