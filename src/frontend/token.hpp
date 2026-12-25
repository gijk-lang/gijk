// What the lexer produces: tokens, and the comments between them.
#pragma once

#include "core/interner.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace gijk {

enum class Tok : std::uint8_t {
    // Structure. Both block styles give the same three tokens.
    Newline,    // the end of a statement
    BlockStart, // ":" at the end of a line, or "{"
    BlockEnd,   // the end of an indented block, or "}"
    Eof,
    Error, // stands for text that was already reported; the parser accepts it silently

    Ident,
    Number,
    // "a {b} c {d} e" is StringHead b StringMiddle d StringTail. Without a {value} it is one String.
    String,
    StringHead,
    StringMiddle,
    StringTail,
    RawString,

    // The 35 reserved words, in the order of SPEC 3.1.
    KwFn, KwStruct, KwEnum, KwContract, KwLet, KwVar, KwRegion, KwUsing, KwView, KwInout, KwParallel, KwComptime,
    KwReturn, KwIf, KwElse, KwMatch, KwFor, KwIn, KwWhile, KwBreak, KwContinue, KwTry, KwCatch, KwAnd, KwOr, KwNot,
    KwExtern, KwImport, KwPub, KwFrom, KwWith, KwAny, KwTrue, KwFalse, KwNone,

    LeftParen, RightParen, LeftBracket, RightBracket,
    FieldsStart, // ".{"
    FieldsEnd,   // the "}" that closes ".{"
    TypeArgs,    // "<" with no space before it
    Less,        // "<" with a space before it
    Greater,     // always one ">"; two that touch are ">>"
    At, Dot, Comma, Colon, Semicolon, Arrow, Question, Bang, Tilde,

    // A line that ends with one of these goes on in the next line.
    Plus, Minus, Star, Slash, Percent, PlusWrap, MinusWrap, StarWrap,
    ShiftLeft,
    ShiftRight, // only in the syntax tree: the lexer gives two Greater
    Amp, Pipe, Caret, EqualEqual, BangEqual, LessEqual, GreaterEqual, QuestionQuestion, DotDot,
    // Assignments, from "=" to the end.
    Equal, PlusEqual, MinusEqual, StarEqual, SlashEqual, PercentEqual, PlusWrapEqual, MinusWrapEqual, StarWrapEqual,
    ShiftLeftEqual, ShiftRightEqual, AmpEqual, PipeEqual, CaretEqual,
};

inline constexpr std::array<std::string_view, 35> kReservedWords{
    "fn",     "struct", "enum",  "contract", "let",      "var", "region", "using", "view", "inout",  "parallel", "comptime",
    "return", "if",     "else",  "match",    "for",      "in",  "while",  "break", "continue", "try", "catch",   "and",
    "or",     "not",    "extern", "import",  "pub",      "from", "with",  "any",   "true", "false",  "none"};

constexpr bool is_reserved_word(Tok t) { return t >= Tok::KwFn && t <= Tok::KwNone; }
constexpr bool is_assignment(Tok t) { return t >= Tok::Equal && t <= Tok::CaretEqual; }

struct Token {
    std::uint32_t start = 0; // bytes [start, end); empty for tokens that are not written in the file
    std::uint32_t end = 0;
    SymId name = SymId::Empty; // for Ident
    Tok kind = Tok::Eof;
    bool space_before = false; // a space, comment or line break
};
static_assert(sizeof(Token) == 16);

struct Comment {
    std::uint32_t start = 0; // with its "//" or "/*"
    std::uint32_t end = 0;
    bool own_line = false; // nothing but spaces and comments before it
};

struct TokenList {
    std::vector<Token> tokens; // never empty: the last one is Eof
    std::vector<Comment> comments;
};

} // namespace gijk
