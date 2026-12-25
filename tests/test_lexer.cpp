#include "frontend/lexer.hpp"

#include "../fuzz/lexer_check.hpp"
#include "check.hpp"

using namespace gijk;

namespace {

// One word per token: { and } are BlockStart and BlockEnd, ; is Newline, and the errors come last.
std::string lexed(std::string_view text) {
    SourceManager sources;
    const FileId file = *sources.add("test.gijk", std::string(text));
    DiagnosticEngine diag(sources);
    Interner names;
    std::string out;
    for (const Token& t : lex(sources, file, names, diag).tokens) {
        const std::string raw(text.substr(t.start, t.end - t.start));
        switch (t.kind) {
        case Tok::Newline: out += "; "; break;
        case Tok::BlockStart: out += "{ "; break;
        case Tok::BlockEnd: out += "} "; break;
        case Tok::RightParen: out += ") "; break;
        case Tok::RightBracket: out += "] "; break;
        case Tok::FieldsStart: out += ".{ "; break;
        case Tok::FieldsEnd: out += ".} "; break;
        case Tok::TypeArgs: out += "T< "; break;
        case Tok::StringTail: out += raw.empty() ? "tail " : raw + ' '; break;
        case Tok::Error: out += "ERROR "; break;
        case Tok::Eof: break;
        default: out += raw + ' '; break;
        }
    }
    for (const Diagnostic& d : diag.all()) out += "!" + std::string(d.info().code) + ' ';
    if (!out.empty()) out.pop_back();
    return out;
}

std::string shown(std::string_view text) {
    SourceManager sources;
    const FileId file = *sources.add("a.gijk", std::string(text));
    DiagnosticEngine diag(sources);
    Interner names;
    lex(sources, file, names, diag);
    return diag.render_terminal();
}

void reserved_words() {
    for (const std::string_view w : kReservedWords) {
        SourceManager sources;
        const FileId file = *sources.add("w", std::string(w) + " " + std::string(w) + "x");
        DiagnosticEngine diag(sources);
        Interner names;
        const TokenList list = lex(sources, file, names, diag);
        CHECK(is_reserved_word(list.tokens[0].kind));
        CHECK(kReservedWords[static_cast<std::size_t>(list.tokens[0].kind) - static_cast<std::size_t>(Tok::KwFn)] == w);
        CHECK(list.tokens[1].kind == Tok::Ident && names.text(list.tokens[1].name) == std::string(w) + "x");
    }
    // Words that other languages reserve, or that older versions of Gijk did, are plain names.
    for (const std::string_view w : {"asm", "union", "null", "async", "await", "class", "def", "self", "Fn", "_", "i"}) {
        SourceManager sources;
        const FileId file = *sources.add("w", std::string(w));
        DiagnosticEngine diag(sources);
        Interner names;
        CHECK(lex(sources, file, names, diag).tokens[0].kind == Tok::Ident);
    }
}

void both_styles_give_the_same_tokens() {
    const std::string want = "fn f ( ) { if a { b ( ) ; } else { if c { d ( ) ; } ; } ; e ( ) ; } ; fn g ( ) { h ; } ;";
    CHECK_SAME(lexed("fn f():\n"
                     "    if a:\n"
                     "        b()\n"
                     "    else:\n"
                     "        if c:\n"
                     "            d()\n"
                     "\n"
                     "    e()\n"
                     "\n"
                     "fn g():\n"
                     "    h\n"),
               want);
    CHECK_SAME(lexed("fn f() {\n"
                     "    if a {\n"
                     "        b()\n"
                     "    } else {\n"
                     "        if c {\n"
                     "            d()\n"
                     "        }\n"
                     "    }\n"
                     "    e()\n"
                     "}\n"
                     "fn g() { h }"),
               want);
    CHECK_SAME(lexed("fn f()\n{ x }\n"), "fn f ( ) ; { x ; } ;"); // the parser rejects this
    CHECK_SAME(lexed("if a { b }\nelse { c }"), "if a { b ; } else { c ; } ;");
}

void newlines() {
    CHECK_SAME(lexed("a\n\n\nb"), "a ; b ;");
    CHECK_SAME(lexed("a b"), "a b ;"); // no line break, no statement end
    CHECK_SAME(lexed("f(a,\n\n  b\n)\nc"), "f ( a , b ) ; c ;");
    CHECK_SAME(lexed("[a\nb]"), "[ a b ] ;");
    CHECK_SAME(lexed("P.{\n    x: 1,\n    y: 2,\n}\nq"), "P .{ x : 1 , y : 2 , .} ; q ;");
    // An operator or comma at the end of a line goes on, and so does "." at the start of the next.
    for (const std::string_view op : {"+", "-", "*", "/", "%", "+%", "-%", "*%", "==", "!=", "<", "<=", ">", ">=", "&",
                                      "|", "^", "<<", ">>", "??", "..", ",", "->", "and", "or", "=", "+=", "-=", "*=",
                                      "/=", "%=", "+%=", "-%=", "*%=", "<<=", ">>=", "&=", "|=", "^="}) {
        const std::string o(op);
        CHECK_SAME(lexed("a " + o + " // note\n\n        b\nc"),
                   "a " + (o == ">>" ? std::string("> >") : o) + " b ; c ;");
    }
    CHECK_SAME(lexed("a\n    .b()\n    // note\n    .c()\nd"), "a . b ( ) . c ( ) ; d ;");
    CHECK_SAME(lexed("f {\n    a\n    // note\n        .b\n}"), "f { a . b ; } ;");
    CHECK_SAME(lexed("a\n.{ x: 1 }"), "a ; .{ x : 1 .} ;"); // ".{" starts a new statement
    CHECK_SAME(lexed("a: List<T>\nb: List<List<T>>\nc"), "a : List T< T > ; b : List T< List T< T > > ; c ;");
    CHECK_SAME(lexed("a!\nb"), "a ! ; b ;");
    CHECK_SAME(lexed("a\r\nb:\r\n    c\r\n"), "a ; b { c ; } ;");
}

void indentation() {
    CHECK_SAME(lexed("a:\n  b:\n     c\nd"), "a { b { c ; } ; } ; d ;");
    CHECK_SAME(lexed("a:\n    b\n  // a comment may stand anywhere\n/* this\n   too */\n    c\n"), "a { b ; c ; } ;");
    CHECK_SAME(lexed("a: // note\n\n    b"), "a { b ; } ;");
    CHECK_SAME(lexed("a\n    b\n    c\nd"), "a ; b ; c ; d ; !E0003"); // one message for both lines
    CHECK_SAME(lexed("  a"), "a ; !E0003");
    CHECK_SAME(lexed("a:\n    b:\n        c\n      d\ne"), "a { b { c ; } ; d ; } ; e ; !E0004");
    CHECK_SAME(lexed("a:\nb"), "a { ERROR ; } ; b ; !E0005");
    CHECK_SAME(lexed("a:"), "a { ERROR ; } ; !E0005");
    CHECK_SAME(lexed("a:\n\tb\n\tc"), "a { b ; c ; } ; !E0002"); // one message for the whole file
    CHECK_SAME(lexed("a\t\nb"), "a ; b ; !E0002");
    CHECK_SAME(lexed("\"\t\" // \t"), "\"\t\" ;"); // fine in text and comments
}

void block_styles() {
    CHECK_SAME(lexed("a:\n    f() catch {\n        b\n    }\n    c"), "a { f ( ) catch { b ; } ; c ; } ;");
    CHECK_SAME(lexed("a:\n    f() catch |e| {\n        if x { b }\n    }"),
               "a { f ( ) catch | e | { if x { b ; } ; } ; } ;");
    CHECK_SAME(lexed("a:\n    f(|x| { x })"), "a { f ( | x | { x ; } ) ; } ;");
    CHECK_SAME(lexed("a:\n    b\nc { d }\ne { f }"), "a { b ; } ; c { d ; } ; e { f ; } ; !E0006");
    CHECK_SAME(lexed("c { d }\na:\n    b"), "c { d ; } ; a { b ; } ; !E0006");
    CHECK_SAME(lexed("a {\n    b:\n        c\n}"), "a { b ERROR ; c ; } ; !E0007");
}

void type_arguments() {
    CHECK_SAME(lexed("List<f32>"), "List T< f32 > ;");
    CHECK_SAME(lexed("a < b"), "a < b ;");
    CHECK_SAME(lexed("a <= b << c"), "a <= b << c ;");
}

void text() {
    CHECK_SAME(lexed(R"("plain")"), R"("plain" ;)");
    CHECK_SAME(lexed(R"("")"), R"("" ;)");
    CHECK_SAME(lexed(R"("a {b} c {d} e")"), R"("a { b } c { d } e" ;)");
    CHECK_SAME(lexed(R"("{{a}} {{{b}}}")"), R"("{{a}} {{{ b }}}" ;)");
    CHECK_SAME(lexed(R"("a \" \{ \\")"), R"("a \" \{ \\" ;)");
    // A text inside a value inside a text, and a block inside a value.
    CHECK_SAME(lexed(R"("Hello, {q("name") ?? "world"}")"), R"("Hello, { q ( "name" ) ?? "world" }" ;)");
    CHECK_SAME(lexed(R"("a{"b{"c{d}"}"}")"), R"("a{ "b{ "c{ d }" }" }" ;)");
    CHECK_SAME(lexed(R"("{xs.map(|x| {x})}")"), R"("{ xs . map ( | x | { x ; } ) }" ;)");
    CHECK_SAME(lexed(R"("{P.{ a: 1 }}")"), R"("{ P .{ a : 1 .} }" ;)");

    CHECK_SAME(lexed("\"abc\nd"), "\"abc ; d ; !E0008");
    CHECK_SAME(lexed("\"abc\\\nd"), "\"abc\\ ; d ; !E0008");
    CHECK_SAME(lexed("\"a {b} c\nd"), "\"a { b } c ; d ; !E0008");
    CHECK_SAME(lexed("print(\"{name\")\nd"), "print ( \"{ name ERROR tail ) ; d ; !E0010");
    CHECK_SAME(lexed("print(\"hi)\nd"), "print ( \"hi) ) ; d ; !E0008");
    CHECK_SAME(lexed("\"{a\n}\""), "\"{ a tail ; \" ; !E0010 !E0015 !E0008");
    CHECK_SAME(lexed("\"a {} b\""), "\"a { ERROR } b\" ; !E0011");
    CHECK_SAME(lexed("\"a } b\""), "\"a } b\" ; !E0012");

    CHECK_SAME(lexed(R"(r"C:\{x}" a)"), R"(r"C:\{x}" a ;)");
    CHECK_SAME(lexed("r\"a\nb\"\nc"), "r\"a\nb\" ; c ;"); // raw text may span lines
    CHECK_SAME(lexed("r\"a\nb"), "r\"a\nb ; !E0009");
    CHECK_SAME(lexed("r \"a\""), "r \"a\" ;");
    CHECK_SAME(lexed("f('hi', 'don)"), "f ( ERROR , ERROR don ) ; !E0018 !E0018");
}

void brackets() {
    CHECK_SAME(lexed("([.{ x: {a} }])"), "( [ .{ x : { a ; } .} ] ) ;");
    CHECK_SAME(lexed("f(a\nlet b"), "f ( a ) ; let b ; !E0013"); // later lines stay readable
    CHECK_SAME(lexed("f(a,\n\nfn g"), "f ( a , ) ; fn g ; !E0013");
    CHECK_SAME(lexed("f(a,\n  fn(T) -> U)"), "f ( a , fn ( T ) -> U ) ;");
    CHECK_SAME(lexed("a { b"), "a { b ; } ; !E0013");
    CHECK_SAME(lexed("(["), "( [ ] ) ; !E0013");
    CHECK_SAME(lexed("(a]"), "( a ) ; !E0014");
    CHECK_SAME(lexed("([a)"), "( [ a ] ) ; !E0014");
    CHECK_SAME(lexed("a)"), "a ; !E0015");
    CHECK_SAME(lexed("\"{a)}\""), "\"{ a }\" ; !E0014");
}

void comments() {
    CHECK_SAME(lexed("a // b\nc /* d */ e"), "a ; c e ;");
    CHECK_SAME(lexed("a /* 1 /* 2 */ 3 */ b"), "a b ;");
    CHECK_SAME(lexed("a /* 1 /* 2 */ b"), "a ; !E0016");
    CHECK_SAME(lexed("a # b\nc"), "a ; c ; !E0017");

    SourceManager sources;
    const FileId file = *sources.add("a", "// one\na /* two */ b // three\n    // four");
    DiagnosticEngine diag(sources);
    Interner names;
    const std::vector<Comment> found = lex(sources, file, names, diag).comments;
    CHECK(found.size() == 4);
    CHECK(found[0].own_line && !found[1].own_line && !found[2].own_line && found[3].own_line);
    CHECK(found[1].start == 9 && found[1].end == 18);
}

void names_and_numbers() {
    CHECK_SAME(lexed("0x1F_a0 0b1_0 1_000 1.5 1e9 1.5e-3 2E+4"), "0x1F_a0 0b1_0 1_000 1.5 1e9 1.5e-3 2E+4 ;");
    CHECK_SAME(lexed("0..n 1.max t.0"), "0 .. n 1 . max t . 0 ;");
    for (const std::string_view bad : {"12abc", "0b102", "0xZ", "1e", "1_000kg", "7й"})
        CHECK_SAME(lexed(bad), std::string(bad) + " ; !E0020");
    CHECK_SAME(lexed("narx = 1"), "narx = 1 ;");
    CHECK_SAME(lexed("нарх = 1"), "нарх = 1 ; !E0019"); // one message for the whole word
    CHECK_SAME(lexed("\"нарх\" // нарх"), "\"нарх\" ;");
    CHECK_SAME(lexed("a $ b"), "a ERROR b ; !E0021");
}

void encoding() {
    CHECK_SAME(lexed(""), "");
    CHECK_SAME(lexed("\n\n// only a comment"), "");
    CHECK_SAME(lexed("\xEF\xBB\xBF" "a:\n    b"), "a { b ; } ;");
    CHECK_SAME(lexed("// 12345678 \xD1\x9E"), "");
    CHECK_SAME(lexed("// 12345678 \xFF \xFE"), "!E0001");
}

void messages_help() {
    CHECK_SAME(shown("fn f():\n    print(\"a } b\")\n"), "error[E0012]: this `}` in a text closes nothing\n"
                                                         "  --> a.gijk:2:14\n"
                                                         "   |\n"
                                                         " 2 |     print(\"a } b\")\n"
                                                         "   |              ^ there is no `{` before it\n"
                                                         "   = help: write `}}` to show a plain brace: `print(\"a }} b\")`\n");
    CHECK_SAME(shown("f(a, b\nlet c = 1\n"), "error[E0013]: this `(` is never closed\n"
                                             "  --> a.gijk:1:2\n"
                                             "   |\n"
                                             " 1 | f(a, b\n"
                                             "   |  ^ it opens here\n"
                                             " 2 | let c = 1\n"
                                             "   | - note: a new statement starts here\n"
                                             "   = help: add the missing `)`\n");

    // The fixes for tabs and indentation give a file without errors.
    const std::string text = "a:\n\tb\n\t  c\nd";
    SourceManager sources;
    const FileId file = *sources.add("a.gijk", text);
    DiagnosticEngine diag(sources);
    Interner names;
    lex(sources, file, names, diag);
    CHECK(diag.error_count() == 2);
    const std::string no_tabs = apply_fixes(text, diag.all()[0].fixes()).value_or("");
    CHECK_SAME(no_tabs, "a:\n    b\n      c\nd");
    DiagnosticEngine second(sources);
    lex(sources, *sources.add("b.gijk", no_tabs), names, second);
    CHECK(second.error_count() == 1);
    CHECK_SAME(apply_fixes(no_tabs, second.all()[0].fixes()).value_or(""), "a:\n    b\n    c\nd");
}

// A small, repeatable version of the fuzzer that runs on every system.
void random_input() {
    static constexpr std::string_view parts[] = {
        "a", " ", "\n", "\n    ", "\n        ", "(", ")", "[", "]", "{", "}", ".{", ":", ":\n    ", "\"", "r\"", "'",
        "\"{", "}\"", "{{", "}}", "\\", "//", "/*", "*/", "#", "\t", "\r\n", "\r", "<", ">", ">>", ".", "..", "+", "|",
        "catch", "else", "let", "fn", "if", "1", "0x", "1e", ",", "@", "$", "й", "\xFF", "\xEF\xBB\xBF"};
    std::uint32_t state = 1;
    const auto next = [&](std::size_t below) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state % below;
    };
    for (int round = 0; round < 10'000; ++round) {
        std::string input;
        for (std::size_t n = next(24); n > 0; --n) input += parts[next(std::size(parts))];
        if (const char* problem = lexer_problem(input)) {
            CHECK_SAME(problem + std::string(" in: ") + input, "");
            return;
        }
    }
    CHECK(lexer_problem(std::string(200'000, '(')) == nullptr); // deep nesting does not use the stack
    std::string deep;
    for (int i = 0; i < 50'000; ++i) deep += "\"{";
    CHECK(lexer_problem(deep) == nullptr);
}

} // namespace

int main() {
    reserved_words();
    both_styles_give_the_same_tokens();
    newlines();
    indentation();
    block_styles();
    type_arguments();
    text();
    brackets();
    comments();
    names_and_numbers();
    encoding();
    messages_help();
    random_input();
    return check::result();
}
