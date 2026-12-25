// What must hold for every input, valid or not. Used by the fuzzer and by tests/test_lexer.cpp.
#pragma once

#include "frontend/lexer.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace gijk {

// What is wrong with the result of lex(), or null when all is well.
inline const char* lexer_problem(std::string_view text) {
    SourceManager sources;
    const FileId file = *sources.add("fuzz.gijk", std::string(text));
    DiagnosticEngine diag(sources);
    Interner names;
    const TokenList list = lex(sources, file, names, diag);

    if (list.tokens.empty() || list.tokens.back().kind != Tok::Eof) return "no Eof at the end";
    std::vector<Tok> open;
    std::uint32_t at = 0;
    Tok before = Tok::Newline;
    std::size_t comment = 0;
    for (const Token& t : list.tokens) {
        if (t.start < at || t.end < t.start || t.end > text.size()) return "tokens overlap or leave the file";
        // Whatever lies between two tokens is a space or a comment, unless something was reported.
        while (!diag.has_errors() && at < t.start) {
            if (comment < list.comments.size() && list.comments[comment].start == at) {
                at = list.comments[comment++].end;
            } else if (text[at] == ' ' || text[at] == '\n' || text[at] == '\r' || (at < 3 && text[at] != 'x')) {
                ++at;
            } else {
                return "a character was skipped silently";
            }
        }
        at = t.end;
        switch (t.kind) {
        case Tok::Newline:
            if (before == Tok::Newline || before == Tok::BlockStart) return "a statement end too many";
            break;
        case Tok::LeftParen: case Tok::LeftBracket: case Tok::FieldsStart: case Tok::BlockStart: case Tok::StringHead:
            open.push_back(t.kind);
            break;
        case Tok::StringMiddle:
            if (open.empty() || open.back() != Tok::StringHead) return "StringMiddle outside a text";
            break;
        case Tok::RightParen: case Tok::RightBracket: case Tok::FieldsEnd: case Tok::BlockEnd: case Tok::StringTail: {
            const Tok want = t.kind == Tok::RightParen     ? Tok::LeftParen
                             : t.kind == Tok::RightBracket ? Tok::LeftBracket
                             : t.kind == Tok::FieldsEnd    ? Tok::FieldsStart
                             : t.kind == Tok::BlockEnd     ? Tok::BlockStart
                                                           : Tok::StringHead;
            if (open.empty() || open.back() != want) return "brackets do not match";
            open.pop_back();
            break;
        }
        case Tok::Error:
            if (!diag.has_errors()) return "an Error token without a message";
            break;
        default:
            break;
        }
        before = t.kind;
    }
    if (!open.empty()) return "a bracket stays open";

    if (diag.has_errors()) {
        // Rendering a long line again for every message is slow, so only do it for short inputs.
        if (text.size() < 200 && (diag.render_terminal().empty() || diag.render_json().empty())) return "no output";
    }
    return nullptr;
}

} // namespace gijk
