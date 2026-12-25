#include "frontend/parser.hpp"

#include "../fuzz/parser_check.hpp"
#include "check.hpp"

#include <algorithm>
#include <filesystem>
#include <vector>

using namespace gijk;

namespace {

struct Parsed {
    std::string text;
    std::string tree;
    std::string errors; // the codes
    std::string shown;
};

Parsed parsed(std::string_view text) {
    SourceManager sources;
    const FileId file = *sources.add("a.gijk", std::string(text));
    DiagnosticEngine diag(sources);
    Interner names;
    const Ast ast = parse(sources, file, lex(sources, file, names, diag), diag);
    Parsed p{std::string(text), dump(ast, text, ast.root), "", diag.render_terminal()};
    for (const Diagnostic& d : diag.all()) p.errors += std::string(d.info().code) + ' ';
    if (!p.errors.empty()) p.errors.pop_back();
    return p;
}

// The tree of one statement inside "fn f():".
std::string statement(const std::string& code) {
    const Parsed p = parsed("fn f():\n    " + code + "\n");
    CHECK_SAME(p.errors, "");
    const std::string before = "(File (Fn (Attributes) (FnSig (Name f) (Generics) (Params) - - -) (Block ";
    CHECK(p.tree.starts_with(before));
    return p.tree.substr(before.size(), p.tree.size() - before.size() - 3);
}

std::string errors(const std::string& code) { return parsed("fn f():\n    " + code + "\n").errors; }

void operators() {
    CHECK_SAME(statement("a + b * c"), "(Binary + (Name a) (Binary * (Name b) (Name c)))");
    CHECK_SAME(statement("a - b - c"), "(Binary - (Binary - (Name a) (Name b)) (Name c))");
    CHECK_SAME(statement("a or b and c == d | e ^ f & g << h"),
               "(Binary or (Name a) (Binary and (Name b) (Binary == (Name c) (Binary | (Name d) (Binary ^ (Name e) "
               "(Binary & (Name f) (Binary << (Name g) (Name h))))))))");
    CHECK_SAME(statement("a >> 0..n +% 1"),
               "(Binary >> (Name a) (Range (Number 0) (Binary +% (Name n) (Number 1))))");
    CHECK_SAME(statement("a > b"), "(Binary > (Name a) (Name b))");
    CHECK_SAME(statement("-a.b"), "(Unary - (Member (Name a) (Name b)))");
    CHECK_SAME(statement("try view x[0] + 1"), "(Binary + (Unary try (Unary view (Index (Name x) (Number 0)))) (Number 1))");
    CHECK_SAME(statement("a[..]"), "(Index (Name a) (Range - -))");
    CHECK_SAME(statement("a[1..]"), "(Index (Name a) (Range (Number 1) -))");
    CHECK_SAME(statement("(a)"), "(Paren (Name a))");
    CHECK_SAME(statement("(a,)"), "(Tuple (Name a))");
}

void values() {
    CHECK_SAME(statement("a ?? return none using r"),
               "(Coalesce (Name a) (Return (Using (Literal none) (Name r))))");
    CHECK_SAME(statement("a catch |e| b ?? c"), "(Catch (Name a) (Name e) (Coalesce (Name b) (Name c)))");
    CHECK_SAME(statement("a catch:\n        b"), "(Catch (Name a) - (Block (Name b)))");
    CHECK_SAME(statement("f(a, n = 1, |x| x)"),
               "(Call (Name f) (Name a) (NamedArg (Name n) (Number 1)) (Closure (Params (Param (Name x) -)) (Name x)))");
    CHECK_SAME(statement("|| 1"), "(Closure (Params) (Number 1))");
    CHECK_SAME(statement("json.parse<List<Order>>(t)"),
               "(Call (Generic (Member (Name json) (Name parse)) (TypeArgs (NamedType (Path (Name List)) "
               "(TypeArgs (NamedType (Path (Name Order)) -))))) (Name t))");
    CHECK_SAME(statement("h.P.{ x: 1 }"), "(StructValue (Member (Name h) (Name P)) (Init (Name x) (Number 1)))");
    CHECK_SAME(statement(".{}"), "(StructValue -)");
    CHECK_SAME(statement("\"a {b} c\""), "(Text (TextPart \"a {) (Name b) (TextPart } c\"))");
    CHECK_SAME(statement("\"{ \"{b}\" }\""), "(Text (TextPart \"{) (Text (TextPart \"{) (Name b) (TextPart }\")) (TextPart }\"))");
}

void statements() {
    CHECK_SAME(statement("let (a, b): (i32, T) = c"),
               "(Let (Names () (Name a) (Name b)) (TupleType (NamedType (Path (Name i32)) -) (NamedType (Path (Name T)) -)) "
               "(Name c))");
    CHECK_SAME(statement("var x: ?view T"), "(Var (Names (Name x)) (OptionalType (ViewType (NamedType (Path (Name T)) -))) -)");
    CHECK_SAME(statement("a.b *%= 2"), "(Assign *%= (Member (Name a) (Name b)) (Number 2))");
    CHECK_SAME(statement("if a:\n        b\n    else if c:\n        d\n    else:\n        e"),
               "(If (Name a) (Block (Name b)) (If (Name c) (Block (Name d)) (Block (Name e))))");
    CHECK_SAME(statement("parallel for x in y:\n        z"), "(ParallelFor (Names (Name x)) (Name y) (Block (Name z)))");
    CHECK_SAME(statement("match a:\n        1, none -> b\n        m.C(x) if x -> c\n        _:\n            d"),
               "(Match (Name a) (Arm (Patterns (Number 1) (Literal none)) - (Name b)) "
               "(Arm (Patterns (CasePattern (Path (Name m) (Name C)) (Names () (Name x)))) (Name x) (Name c)) "
               "(Arm (Patterns (CasePattern (Path (Name _)) -)) - (Block (Name d))))");
}

void declarations() {
    CHECK_SAME(parsed("@a(1, b = 2)\n@c\npub comptime fn f<T: A + B, comptime N: u8>(comptime x: T, y) -> T from x, y with IO.Net, B:\n    x\n").tree,
               "(File (Fn pub comptime (Attributes (Attribute () (Name a) (Number 1) (NamedArg (Name b) (Number 2))) "
               "(Attribute (Name c))) (FnSig (Name f) (Generics (GenericParam (Name T) (Path (Name A)) (Path (Name B))) "
               "(GenericParam comptime (Name N) (NamedType (Path (Name u8)) -))) "
               "(Params (Param comptime (Name x) (NamedType (Path (Name T)) -)) (Param (Name y) -)) "
               "(NamedType (Path (Name T)) -) (From (Name x) (Name y)) (With (Path (Name IO) (Name Net)) (Path (Name B)))) "
               "(Block (Name x))))");
    CHECK_SAME(parsed("import a.b\npub let N: i32 = 1\nenum E:\n    A\n    B(x: T)\n").tree,
               "(File (Import (Path (Name a) (Name b))) (Const pub (Attributes) (Name N) (NamedType (Path (Name i32)) -) "
               "(Number 1)) (Enum (Attributes) (Name E) (Generics) (Cases (Case (Name A)) (Case (Name B) (Param (Name x) "
               "(NamedType (Path (Name T)) -))))))");
    CHECK_SAME(parsed("fn f(h: [u8; 4], g: fn(A, view B) -> C with IO, D) -> A ! B ! C:\n    x\n").errors, "");
    CHECK_SAME(parsed("").tree, "(File)");
}

// One run shows several errors, and one mistake gives one message.
void recovery() {
    const Parsed p = parsed("fn a():\n"
                            "    let = 1\n"
                            "    b c\n"
                            "    if x = 1:\n"
                            "        d e\n"
                            "    good()\n"
                            "\n"
                            "struct S:\n"
                            "    x i32\n"
                            "    y: i32\n"
                            "\n"
                            "fn b(x: ):\n"
                            "    1 +\n");
    CHECK_SAME(p.errors, "E0101 E0109 E0113 E0109 E0101 E0101 E0101");
    CHECK(p.tree.find("(Call (Name good))") != std::string::npos);
    CHECK(p.tree.find("(Field (Name y)") != std::string::npos);

    CHECK_SAME(errors("if x\n        y\n    z"), "E0102");
    CHECK_SAME(errors("if x\n    y"), "E0102");
    CHECK_SAME(errors("for a, b in c:\n        d"), "E0121");
    CHECK_SAME(errors("print('hi')"), "E0018");
    CHECK_SAME(errors("print(\"hi)\n    x"), "E0008");
    CHECK_SAME(errors("print(\"{a\")\n    x"), "E0010");
    CHECK_SAME(errors("f(a, b\n    let c = 1"), "E0013");
    CHECK_SAME(errors("f(a, b +\n    let c = 1"), "E0013");
    CHECK_SAME(errors("a $ b"), "E0021");
    CHECK_SAME(errors("if a && b || !c:\n        d"), "E0123"); // the first one is enough
    CHECK_SAME(errors("x: i32 = 5"), "E0125");
    CHECK_SAME(errors("while i<n-1:\n        x"), "E0107");
    CHECK_SAME(errors("a = 1;\n    b = 2;"), "E0110 E0110");
    CHECK_SAME(errors("return return"), "E0101");
    // Habits from Python: one error each, and the lines after them are still checked.
    CHECK_SAME(errors("print(f\"{a}\")\nlet b = {}\nlet c = {\"a\": 1}\nlet d = $"), "E0021 E0101 E0101 E0101"); // the lexer comes first
    CHECK_SAME(parsed("fn f()\n{\n    a b\n}\n").errors, "E0126 E0109");
    CHECK_SAME(parsed("fn f() {").errors, "E0013");
    CHECK_SAME(parsed("fn f():\n").errors, "E0005");
    CHECK_SAME(parsed("let a = 1\nx = a\nprint(x)\nfn f():\n    a\n").errors, "E0105"); // once for a whole script
    CHECK_SAME(parsed("class A:\n    x: i32\n").errors, "E0116");
}

void messages() {
    CHECK_SAME(parsed("fn f():\n    while i<n - 1:\n        x\n").shown,
               "error[E0107]: a comparison has a space on both sides of `<`\n"
               "  --> a.gijk:2:12\n"
               "   |\n"
               " 2 |     while i<n - 1:\n"
               "   |            ^ without a space, this starts a type, as in `List<i32>`\n"
               "   = help: write it like this: `while i < n - 1:`\n");
    CHECK_SAME(parsed("let a = b or not x.y == z + 1 and c\n").shown,
               "error[E0128]: `not` before a comparison needs `( )`\n"
               "  --> a.gijk:1:14\n"
               "   |\n"
               " 1 | let a = b or not x.y == z + 1 and c\n"
               "   |              ^^^^^^^^^^^^^^^^ it is not clear what `not` belongs to here\n"
               "   = help: write it like this: `let a = b or not (x.y == z + 1) and c`\n");
    CHECK_SAME(errors("!a == b"), "E0123");
    CHECK_SAME(parsed("struct S:\n    a: T\n    @cold @receipt(n = g(1))\n    pub fn f():\n        x\n").shown,
               "error[E0129]: a function inside a struct cannot have an attribute\n"
               "  --> a.gijk:3:5\n"
               "   |\n"
               " 3 |     @cold @receipt(n = g(1))\n"
               "   |     ^^^^^ `@cold` cannot be here\n"
               "   = help: write a function outside the struct with `@cold`, and call it from this one\n");
    CHECK_SAME(parsed("struct S:\n    @a\n    b: T\n").errors, "E0115");
}

// ---- The two block styles ----

// Writes a file again with { } blocks, from its tokens.
std::string with_braces(std::string_view text, const TokenList& list) {
    std::string out;
    int texts = 0; // values inside texts stay on one line
    for (const Token& t : list.tokens) {
        texts += (t.kind == Tok::StringHead) - (t.kind == Tok::StringTail);
        if (t.kind == Tok::Newline) {
            out += texts > 0 ? ' ' : '\n';
            continue;
        }
        if (t.space_before && !out.empty() && out.back() != '\n') out += ' ';
        if (t.kind == Tok::BlockStart) out += texts > 0 ? " { " : " {\n";
        else if (t.kind == Tok::BlockEnd) out += "}";
        else out += text.substr(t.start, t.end - t.start);
    }
    return out;
}

void both_styles_give_the_same_tree() {
    std::size_t files = 0;
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(GIJK_TEST_DIR "/syntax/accept")) paths.push_back(entry.path());
    std::sort(paths.begin(), paths.end());
    for (const auto& path : paths) {
        ++files;
        const std::string name = path.filename().string();
        SourceManager sources;
        DiagnosticEngine diag(sources);
        Interner names;
        const FileId a = *sources.add(name, check::read("syntax/accept/" + name));
        const TokenList tokens = lex(sources, a, names, diag);
        const Ast first = parse(sources, a, tokens, diag);
        const FileId b = *sources.add(name + " with braces", with_braces(sources.file(a).text(), tokens));
        const Ast second = parse(sources, b, lex(sources, b, names, diag), diag);
        CHECK_SAME(diag.render_terminal(), "");
        CHECK(same_tree(first, sources.file(a).text(), second, sources.file(b).text()));
        CHECK(!same_tree(first, sources.file(a).text(), Ast(parse(sources, a, {{Token{}}, {}}, diag)), ""));
    }
    CHECK(files >= 20);

    // The showcase, written by hand in both styles.
    CHECK_SAME(parsed(check::read("syntax/accept/plan_showcase.gijk")).tree,
               parsed(check::read("syntax/accept/showcase_braces.gijk")).tree);
}

// ---- Limits ----

std::string repeat(std::string_view s, int n) {
    std::string out;
    for (int i = 0; i < n; ++i) out += s;
    return out;
}

void depth() {
    CHECK_SAME(errors(repeat("(", 300) + "a" + repeat(")", 300)), "");
    CHECK_SAME(errors(repeat("(", 100'000) + "a" + repeat(")", 100'000)), "E0114");
    // Every way to nest, far past the limit. The first half uses the most stack for each level.
    for (const auto& [open, middle, close] : std::vector<std::array<std::string, 3>>{
             {"a or a and a == a | a ^ a & a << a .. a + a * (", "a", ")"},
             {"a or a and a == a | a ^ a & a << a .. a + a * f(|x| x, ", "a", ")"},
             {"a or a and a == a | a ^ a & a << a .. a + a * [", "a", "]"},
             {"a[", "a", "]"},
             {".{ a: ", "1", "}"},
             {"- ", "a", ""},
             {"not ", "a", ""},
             {"|x| ", "a", ""},
             {"a catch ", "a", ""},
             {"a ?? return ", "a", ""},
             {"match a { b -> ", "a", "}"},
             {"|x| { if a { ", "a", "} }"},
             {"if a { ", "a", " }"},
             {"\"{", "a", "}\""},
             {"a + ", "a", ""},
             {"a.", "a", ""},
             {"a ?? ", "a", ""},
             {"if a { b } else ", "if a { b }", ""}}) {
        const std::string code = "fn f() {\n" + repeat(open, 5'000) + middle + repeat(close, 5'000) + "\n}\n";
        CHECK_SAME(parsed(code).errors, "E0114");
        CHECK(parser_problem(code) == nullptr);
    }
    for (const auto& [open, close] : std::vector<std::array<std::string, 2>>{
             {"view ", ""}, {"List<", ">"}, {"[", "]"}, {"(", ")"}, {"fn(", ")"}, {"A ! ", ""}}) {
        const std::string code = "let a: " + repeat(open, 5'000) + "T" + repeat(close, 5'000) + " = 1\n";
        CHECK_SAME(parsed(code).errors, "E0114");
    }
    CHECK_SAME(parsed("let a = f<" + repeat("List<", 5'000) + "T" + repeat(">", 5'000) + ">(1)\n").errors, "E0114");
}

// Around the limit the outer nodes are the ones that are too high. The root must stay a File there too.
void depth_at_the_limit() {
    for (int n = kMaxDepth - 20; n <= static_cast<int>(kMaxDepth) + 5; ++n) {
        for (const std::string& code : {"let a = " + repeat("[", n) + repeat("]", n) + "\n",
                                        "fn f():\n    " + repeat("[", n) + repeat("]", n) + "\n", "fn f():\n    " + repeat("- ", n) + "a\n",
                                        "fn f():\n    x + ? " + repeat("[", n) + "\n"}) {
            const char* problem = parser_problem(code);
            CHECK_SAME(problem == nullptr ? "" : problem + (" with " + std::to_string(n) + " levels in: " + code.substr(0, 20)), "");
        }
    }
}

void random_input() {
    static constexpr std::string_view parts[] = {
        "a", "B", " ", "\n", "\n    ", "\n        ", "(", ")", "[", "]", " {", "}", ".{", ":", ":\n    ", "\"{", "}\"", "\"t\"",
        "<", " < ", ">", ".", "..", " + ", "-", "|", " catch ", " else ", "let ", "fn f()", "if ", "match ", " -> ", "1", ",",
        " = ", "@", "?", "!", "??", " using ", "struct S", "enum E", "return", "for ", " in ", "view ", "extern ", "contract C",
        "import ", ";", "pub ", " with ", " from ", "comptime ", "try ", "'"};
    std::uint32_t state = 7;
    const auto next = [&](std::size_t below) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state % below;
    };
    for (int round = 0; round < 10'000; ++round) {
        std::string input = next(2) == 0 ? "fn f():\n    " : "";
        for (std::size_t n = next(24); n > 0; --n) input += parts[next(std::size(parts))];
        if (const char* problem = parser_problem(input)) {
            CHECK_SAME(problem + std::string(" in: ") + input, "");
            return;
        }
    }
}

} // namespace

int main() {
    operators();
    values();
    statements();
    declarations();
    recovery();
    messages();
    both_styles_give_the_same_tree();
    depth();
    depth_at_the_limit();
    random_input();
    return check::result();
}
