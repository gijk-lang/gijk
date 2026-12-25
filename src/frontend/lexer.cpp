#include "frontend/lexer.hpp"

#include "core/utf8.hpp"

#include <cstring>
#include <optional>
#include <string>

namespace gijk {
namespace {

// ---- Characters -------------------------------------------------------------------------------

constexpr bool is_digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
constexpr bool is_ascii(char c) { return static_cast<unsigned char>(c) < 0x80; }
// Other letters are read as part of a name too, so that one message covers the whole word.
constexpr bool is_word(char c) { return is_letter(c) || is_digit(c) || !is_ascii(c); }
constexpr bool is_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

// ---- Reserved words ---------------------------------------------------------------------------

// Each reserved word gets its own slot. kSeed was found by trying odd numbers; if the words change, the
// check below fails and a new one is needed.
constexpr std::uint32_t kSeed = 275489;

constexpr std::size_t word_slot(std::string_view w) {
    const auto at = [&](std::size_t i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(w[i])); };
    const auto size = static_cast<std::uint32_t>(w.size());
    const std::uint32_t mixed = at(0) | at(1) << 8 | (at(w.size() / 2) ^ size) << 16 | at(w.size() - 1) << 24;
    return (mixed * kSeed) >> 25;
}

struct WordTable {
    std::array<std::uint8_t, 128> slots{}; // index into kReservedWords, plus 1
    bool every_word_alone = true;
};

constexpr WordTable make_word_table() {
    WordTable table;
    for (std::size_t i = 0; i < kReservedWords.size(); ++i) {
        std::uint8_t& slot = table.slots[word_slot(kReservedWords[i])];
        if (slot != 0) table.every_word_alone = false;
        slot = static_cast<std::uint8_t>(i + 1);
    }
    return table;
}
constexpr WordTable kWordTable = make_word_table();
static_assert(kWordTable.every_word_alone);

constexpr Tok word_kind(std::string_view word) {
    if (word.size() < 2 || word.size() > 8) return Tok::Ident;
    const std::uint8_t slot = kWordTable.slots[word_slot(word)];
    if (slot == 0 || kReservedWords[slot - 1u] != word) return Tok::Ident;
    return static_cast<Tok>(static_cast<std::uint8_t>(Tok::KwFn) + slot - 1);
}

// ---- Newline rules ----------------------------------------------------------------------------

constexpr bool is_open_paren(Tok t) { return t == Tok::LeftParen || t == Tok::LeftBracket || t == Tok::FieldsStart; }

// Words that only begin a statement or declaration. Inside ( or [ they show that a bracket was forgotten.
constexpr bool begins_statement(Tok t) {
    switch (t) {
    case Tok::KwPub: case Tok::KwStruct: case Tok::KwEnum: case Tok::KwContract: case Tok::KwImport:
    case Tok::KwExtern: case Tok::KwLet: case Tok::KwVar: case Tok::KwRegion: case Tok::KwWhile: case Tok::KwFor:
    case Tok::KwIf: case Tok::KwElse: case Tok::KwParallel:
        return true;
    default:
        return false;
    }
}

// ---- The lexer --------------------------------------------------------------------------------

class Lexer {
public:
    Lexer(const SourceManager& sources, FileId file, Interner& names, DiagnosticEngine& diag)
        : text_(sources.file(file).text()), size_(sources.file(file).size()), file_(file), names_(names), diag_(diag) {
        out_.tokens.reserve(text_.size() / 4 + 16);
    }

    TokenList run() {
        check_encoding();
        if (text_.starts_with("\xEF\xBB\xBF")) at_ = 3; // the mark some Windows editors write
        line_start_ = at_;
        bool first = true;
        for (;;) {
            const Gap gap = skip_gap();
            if (at_ == size_) break;
            if (gap.newline || first) begin_line(gap.column);
            first = false;
            space_ = gap.any;
            token();
        }
        finish();
        return std::move(out_);
    }

private:
    struct Open {
        Tok kind; // LeftParen, LeftBracket, FieldsStart, BlockStart, or StringHead for a { in a text
        std::uint32_t at;
        std::uint32_t text = 0; // for StringHead: where the text begins
    };

    struct Gap {
        bool any = false;
        bool newline = false;
        std::uint32_t column = 0; // of the next token's line, when newline is set
    };

    // ---- Reading ----

    char peek(std::uint32_t ahead = 0) const { return at_ + ahead < size_ ? text_[at_ + ahead] : '\0'; }
    bool looking_at(std::string_view s) const { return text_.substr(at_).starts_with(s); }
    Span span(std::uint32_t start, std::uint32_t end) const { return {file_, start, end}; }
    std::string text_of(std::uint32_t start, std::uint32_t end) const {
        return std::string(text_.substr(start, end - start));
    }

    std::uint32_t character_end(std::uint32_t at) const { return at + utf8::decode(text_, at).length; }

    // ---- Writing ----

    Tok last() const { return out_.tokens.empty() ? Tok::Newline : out_.tokens.back().kind; }
    std::uint32_t last_end() const { return out_.tokens.empty() ? at_ : out_.tokens.back().end; }

    void put(Tok kind, std::uint32_t start, std::uint32_t end) {
        out_.tokens.push_back({start, end, SymId::Empty, kind, space_});
    }
    void put_empty(Tok kind) { put(kind, last_end(), last_end()); }

    // The end of a statement. Never doubled, and never right after the start of a block.
    void put_newline() {
        if (last() != Tok::Newline && last() != Tok::BlockStart) put_empty(Tok::Newline);
    }

    void put_block_end(std::uint32_t start, std::uint32_t end) {
        put_newline();
        put(Tok::BlockEnd, start, end);
    }

    // ---- Whole file ----

    void check_encoding() {
        for (std::uint32_t i = 0; i < size_;) {
            std::uint64_t eight = 0;
            if (size_ - i >= 8) {
                std::memcpy(&eight, text_.data() + i, 8);
                if ((eight & 0x8080'8080'8080'8080u) == 0) {
                    i += 8;
                    continue;
                }
            }
            const utf8::Decoded c = utf8::decode(text_, i);
            if (!c.valid) {
                diag_.report(msg("E0001"), span(i, i + 1));
                return; // one bad byte means the whole file has another encoding
            }
            i += c.length;
        }
    }

    // ---- Between tokens ----

    Gap skip_gap() {
        Gap gap;
        bool own_line = out_.tokens.empty();
        std::uint32_t column = 0;
        bool at_line_start = own_line;
        while (at_ < size_) {
            const char c = text_[at_];
            if (c == ' ') {
                ++at_;
            } else if (c == '\n' || (c == '\r' && peek(1) == '\n')) {
                if (values_open_ > 0) break; // token() reports it
                at_ += c == '\r' ? 2 : 1;
                line_start_ = at_;
                tab_columns_ = 0;
                gap.newline = own_line = at_line_start = true;
                gap.any = true;
                continue;
            } else if (c == '\t') {
                tab();
            } else if (c == '/' && (peek(1) == '/' || peek(1) == '*')) {
                // A line that begins with a comment is indented to where the comment begins.
                if (at_line_start) column = at_ - line_start_ + tab_columns_;
                at_line_start = false;
                const std::uint32_t start = at_;
                if (peek(1) == '/') line_comment();
                else block_comment();
                out_.comments.push_back({start, at_, own_line});
            } else {
                break;
            }
            gap.any = true;
        }
        gap.column = at_line_start ? at_ - line_start_ + tab_columns_ : column;
        tab_columns_ = 0;
        return gap;
    }

    // One message for the whole file, with a fix for every tab.
    void tab() {
        const std::uint32_t start = at_;
        while (peek() == '\t') ++at_;
        if (first_tab_ == nullptr) first_tab_ = &diag_.report(msg("E0002"), span(start, at_));
        for (std::uint32_t i = start; i < at_; ++i) first_tab_->fix(span(i, i + 1), "    ");
        tab_columns_ += 3 * (at_ - start); // each counts as 4 columns
    }

    void line_comment() {
        const std::size_t end = text_.find('\n', at_);
        at_ = end == std::string_view::npos ? size_ : static_cast<std::uint32_t>(end);
        if (end != std::string_view::npos && text_[at_ - 1] == '\r') --at_;
    }

    void block_comment() {
        const std::uint32_t start = at_;
        std::uint32_t depth = 0;
        while (at_ < size_) {
            if (looking_at("/*")) {
                ++depth;
                at_ += 2;
            } else if (looking_at("*/")) {
                at_ += 2;
                if (--depth == 0) return;
            } else {
                if (text_[at_] == '\n') line_start_ = at_ + 1;
                ++at_;
            }
        }
        diag_.report(msg("E0016"), span(start, start + 2));
    }

    // ---- Lines and blocks ----

    // Does the line that just ended go on, because of its last token?
    bool line_continues() const {
        const Tok t = last();
        if (t == Tok::Comma || t == Tok::Arrow || t == Tok::KwAnd || t == Tok::KwOr || t == Tok::KwNot ||
            t == Tok::Less || (t >= Tok::Plus && t <= Tok::CaretEqual))
            return true;
        if (t != Tok::Greater) return false;
        // "a >" and "a >>" go on; the end of "List<T>" and "List<List<T>>" does not.
        const std::size_t n = out_.tokens.size();
        if (out_.tokens[n - 1].space_before) return true;
        return n >= 2 && out_.tokens[n - 2].kind == Tok::Greater && out_.tokens[n - 2].space_before;
    }

    Tok word_ahead() const {
        std::uint32_t end = at_;
        while (end < size_ && is_word(text_[end])) ++end;
        return word_kind(text_.substr(at_, end - at_));
    }

    // Called before the first token of every line that has one.
    void begin_line(std::uint32_t column) {
        const Tok next = word_ahead();
        if (!open_.empty() && is_open_paren(open_.back().kind)) {
            const bool forgotten = begins_statement(next) || (next == Tok::KwFn && column == 0);
            if (!forgotten) return; // line breaks do not count here
            report_unclosed(open_.back(), span(at_, at_), 1);
            while (!open_.empty() && is_open_paren(open_.back().kind)) close_quietly();
        }
        if (last() == Tok::Colon && begin_block(column)) return;
        if (line_continues()) return;
        if (peek() == '.' && peek(1) != '{' && !out_.tokens.empty() && last() != Tok::BlockStart) return;

        if (open_.empty()) {
            put_newline();
            end_blocks(column);
        }
        // "else" belongs to the block before it, in both styles.
        if (next == Tok::KwElse && last() == Tok::Newline && out_.tokens.size() >= 2 &&
            out_.tokens[out_.tokens.size() - 2].kind == Tok::BlockEnd) {
            out_.tokens.pop_back();
        } else if (next != Tok::KwElse || last() != Tok::BlockEnd) {
            put_newline();
        }
    }

    // The last token is ":" at the end of a line. False when there is no indented line after it.
    bool begin_block(std::uint32_t column) {
        Token& colon = out_.tokens.back();
        if (!open_.empty()) {
            diag_.report(msg("E0007"), span(colon.start, colon.end)).note(0, span(open_.back().at, open_.back().at + 1));
            colon.kind = Tok::Error;
            return false;
        }
        colon.kind = Tok::BlockStart;
        note_style(colon.start, true);
        if (column > indents_.back()) {
            indents_.push_back(column);
            forgiven_.reset();
            return true;
        }
        empty_block(colon);
        return false;
    }

    void empty_block(const Token colon) {
        diag_.report(msg("E0005"), span(colon.start, colon.end));
        put_empty(Tok::Error);
        put_empty(Tok::Newline);
        put_empty(Tok::BlockEnd);
    }

    // Does the line that just ended start with a word that needs a block? The last token is its Newline.
    bool begins_block() const {
        if (last() != Tok::Newline || out_.tokens.size() < 2) return false;
        std::size_t first = out_.tokens.size() - 1;
        while (first > 0 && out_.tokens[first - 1].kind != Tok::Newline &&
               out_.tokens[first - 1].kind != Tok::BlockStart && out_.tokens[first - 1].kind != Tok::BlockEnd)
            --first;
        if (out_.tokens[first].kind == Tok::KwPub) ++first;
        switch (out_.tokens[first].kind) {
        case Tok::KwFn: case Tok::KwStruct: case Tok::KwEnum: case Tok::KwContract: case Tok::KwIf: case Tok::KwElse:
        case Tok::KwFor: case Tok::KwWhile: case Tok::KwMatch: case Tok::KwRegion: case Tok::KwParallel:
            return true;
        default:
            return false;
        }
    }

    void end_blocks(std::uint32_t column) {
        const std::size_t before = indents_.size();
        while (column < indents_.back()) {
            indents_.pop_back();
            put_block_end(last_end(), last_end());
        }
        const std::uint32_t level = indents_.back();
        if (column == level) {
            forgiven_.reset();
            return;
        }
        if (forgiven_ == column) return; // the line above has the same mistake
        if (indents_.size() == before && begins_block()) {
            // "if x" without its ":". Go on as if it were there.
            Token& end = out_.tokens.back();
            diag_.report(msg("E0102"), span(end.start, end.start)).fix(span(end.start, end.start), ":");
            end.kind = Tok::BlockStart;
            note_style(end.start, true);
            indents_.push_back(column);
            return;
        }
        forgiven_ = column;
        const std::string here = std::to_string(column), want = std::to_string(level);
        const Span spaces = span(at_ - std::min(at_, column), at_);
        Diagnostic& d = diag_.report(indents_.size() == before ? msg("E0003") : msg("E0004"), span(at_, at_), {here, want});
        // Only when the line has no tab or comment before its first token.
        if (text_.substr(spaces.start, spaces.end - spaces.start).find_first_not_of(' ') == std::string_view::npos)
            d.fix(spaces, std::string(level, ' '));
    }

    // One file uses one style. `{ }` after catch and in closures is allowed in both.
    void note_style(std::uint32_t at, bool colon) {
        if (!style_) {
            style_ = Style{at, colon};
        } else if (style_->colon != colon && !style_reported_) {
            style_reported_ = true;
            diag_.report(msg("E0006"), span(at, at + 1),
                         {colon ? ":" : "{ }", colon ? "{ }" : ":"})
                .note(0, span(style_->at, style_->at + 1));
        }
    }

    // ---- Brackets ----

    static std::string opener_text(Tok kind) {
        return kind == Tok::LeftParen ? "(" : kind == Tok::LeftBracket ? "[" : kind == Tok::FieldsStart ? ".{" : "{";
    }
    static std::string closer_text(Tok kind) {
        return kind == Tok::LeftParen ? ")" : kind == Tok::LeftBracket ? "]" : "}";
    }

    Span opener_span(const Open& o) const { return span(o.at, o.at + (o.kind == Tok::FieldsStart ? 2 : 1)); }

    void report_unclosed(const Open& o, Span where, std::size_t note) {
        diag_.report(msg("E0013"), opener_span(o), {opener_text(o.kind), closer_text(o.kind)}).note(note, where);
    }

    void open(Tok kind, std::uint32_t length) {
        put(kind, at_, at_ + length);
        open_.push_back({kind, at_, 0});
        at_ += length;
    }

    void put_closer(Tok opener, std::uint32_t start, std::uint32_t end) {
        switch (opener) {
        case Tok::LeftParen: put(Tok::RightParen, start, end); break;
        case Tok::LeftBracket: put(Tok::RightBracket, start, end); break;
        case Tok::FieldsStart: put(Tok::FieldsEnd, start, end); break;
        case Tok::StringHead: put(Tok::StringTail, start, end); break;
        default: put_block_end(start, end); break;
        }
    }

    // Closes the innermost bracket with a token that is not in the file.
    void close_quietly() {
        const Open o = open_.back();
        open_.pop_back();
        if (o.kind == Tok::StringHead) --values_open_;
        put_closer(o.kind, last_end(), last_end());
    }

    void close(char c) {
        const auto fits = [&](const Open& o) { return closer_text(o.kind)[0] == c; };
        if (open_.empty()) {
            diag_.report(msg("E0015"), span(at_, at_ + 1), {std::string(1, c), c == ')' ? "(" : c == ']' ? "[" : "{"})
                .fix(span(at_, at_ + 1), "");
            ++at_;
            return;
        }
        if (!fits(open_.back())) {
            const Open o = open_.back();
            diag_.report(msg("E0014"), span(at_, at_ + 1), {std::string(1, c), opener_text(o.kind), closer_text(o.kind)})
                .note(0, opener_span(o));
            // Close up to the bracket this one belongs to. If there is none, it stands for the innermost.
            std::size_t i = open_.size();
            while (i > 0 && !fits(open_[i - 1])) --i;
            // A closing bracket never reaches out of the {value} of a text.
            for (std::size_t j = i; j < open_.size() && i > 0; ++j)
                if (open_[j].kind == Tok::StringHead) i = 0;
            if (i == 0) {
                if (open_.back().kind != Tok::StringHead) close_quietly();
                ++at_;
                return;
            }
            while (open_.size() > i) close_quietly();
        }
        const Open o = open_.back();
        open_.pop_back();
        if (o.kind == Tok::StringHead) {
            --values_open_;
            if (last() == Tok::StringHead || last() == Tok::StringMiddle) {
                diag_.report(msg("E0011"), span(o.at, at_ + 1));
                put_empty(Tok::Error);
            }
            string_part(at_, o.text, false);
            return;
        }
        put_closer(o.kind, at_, at_ + 1);
        ++at_;
    }

    // ---- Text ----

    // Reads from `start` (a quote, or the } after a value) to the closing quote or the next value.
    // `text` is the opening quote.
    void string_part(std::uint32_t start, std::uint32_t text, bool first) {
        at_ = start + 1;
        while (at_ < size_) {
            const char c = text_[at_];
            if (c == '\n' || (c == '\r' && peek(1) == '\n')) break;
            if (c == '\\') {
                ++at_;
                if (at_ < size_ && text_[at_] != '\n' && text_[at_] != '\r') ++at_;
            } else if (looking_at("{{") || looking_at("}}")) {
                at_ += 2;
            } else if (c == '{') {
                put(first ? Tok::StringHead : Tok::StringMiddle, start, at_ + 1);
                open_.push_back({Tok::StringHead, at_, text});
                if (values_open_++ == 0) outer_value_ = at_;
                ++at_;
                return;
            } else if (c == '}') {
                diag_.report(msg("E0012"), span(at_, at_ + 1)).fix(span(at_, at_), "}");
                ++at_;
            } else if (c == '"') {
                ++at_;
                put(first ? Tok::String : Tok::StringTail, start, at_);
                return;
            } else {
                ++at_;
            }
        }
        // Inside a value, the quote was probably meant to end the outer text, so point at its {.
        if (values_open_ > 0 && first) {
            put(Tok::Error, start, at_);
            return unclosed_value();
        }
        put(first ? Tok::String : Tok::StringTail, start, at_);
        if (values_open_ > 0) return unclosed_value();
        diag_.report(msg("E0008"), span(text, text + 1));
        close_line();
    }

    void unclosed_value() {
        diag_.report(msg("E0010"), span(outer_value_, outer_value_ + 1));
        while (values_open_ > 0) close_quietly();
        close_line();
    }

    // A text without its closing quote also swallowed the brackets after it, as in: print("hello)
    void close_line() {
        while (!open_.empty() && is_open_paren(open_.back().kind) && open_.back().at >= line_start_) close_quietly();
    }

    void raw_string() {
        const std::uint32_t start = at_;
        const std::size_t end = text_.find('"', at_ + 2);
        if (end == std::string_view::npos) {
            diag_.report(msg("E0009"), span(start, start + 2));
            at_ = size_;
        } else {
            for (std::uint32_t i = start; i < end; ++i)
                if (text_[i] == '\n') line_start_ = i + 1;
            at_ = static_cast<std::uint32_t>(end) + 1;
        }
        put(Tok::RawString, start, at_);
    }

    // 'text' is a common habit from Python.
    void single_quote() {
        const std::uint32_t start = at_;
        std::uint32_t end = at_ + 1;
        while (end < size_ && text_[end] != '\'' && text_[end] != '\n' && text_[end] != '"') ++end;
        Diagnostic& d = diag_.report(msg("E0018"), span(start, start + 1));
        ++at_;
        if (end < size_ && text_[end] == '\'') {
            d.fix(span(start, start + 1), "\"").fix(span(end, end + 1), "\"");
            at_ = end + 1;
        }
        put(Tok::Error, start, at_);
    }

    // ---- Words and numbers ----

    void word() {
        const std::uint32_t start = at_;
        bool ascii = true;
        while (at_ < size_ && is_word(text_[at_])) {
            ascii = ascii && is_ascii(text_[at_]);
            ++at_;
        }
        const std::string_view text = text_.substr(start, at_ - start);
        if (!ascii) diag_.report(msg("E0019"), span(start, at_), {std::string(text)});
        const Tok kind = word_kind(text);
        put(kind, start, at_);
        if (kind == Tok::Ident) out_.tokens.back().name = names_.intern(text);
    }

    void digits() {
        while (is_digit(peek()) || peek() == '_') ++at_;
    }

    void number() {
        const std::uint32_t start = at_;
        if (peek() == '0' && peek(1) == 'x' && (is_hex(peek(2)) || peek(2) == '_')) {
            at_ += 2;
            while (is_hex(peek()) || peek() == '_') ++at_;
        } else if (peek() == '0' && peek(1) == 'b' && (peek(2) == '0' || peek(2) == '1' || peek(2) == '_')) {
            at_ += 2;
            while (peek() == '0' || peek() == '1' || peek() == '_') ++at_;
        } else {
            digits();
            if (peek() == '.' && is_digit(peek(1))) {
                ++at_;
                digits();
            }
            const std::uint32_t sign = peek(1) == '+' || peek(1) == '-' ? 1 : 0;
            if ((peek() == 'e' || peek() == 'E') && is_digit(peek(1 + sign))) {
                at_ += 1 + sign;
                while (is_digit(peek())) ++at_;
            }
        }
        if (at_ < size_ && is_word(text_[at_])) {
            while (at_ < size_ && is_word(text_[at_])) ++at_;
            diag_.report(msg("E0020"), span(start, at_), {text_of(start, at_)});
        }
        put(Tok::Number, start, at_);
    }

    // ---- One token ----

    void symbol(Tok kind, std::uint32_t length) {
        put(kind, at_, at_ + length);
        at_ += length;
    }

    // "op" or "op=".
    void with_equal(Tok plain, Tok equal, std::uint32_t length = 1) {
        if (peek(length) == '=') symbol(equal, length + 1);
        else symbol(plain, length);
    }

    // "op", "op=", "op%" or "op%=".
    void arithmetic(Tok plain, Tok equal, Tok wrap, Tok wrap_equal) {
        if (peek(1) == '%') with_equal(wrap, wrap_equal, 2);
        else with_equal(plain, equal);
    }

    void token() {
        const char c = text_[at_];
        if (c == 'r' && peek(1) == '"') return raw_string();
        if (is_letter(c)) return word();
        if (is_digit(c)) return number();
        switch (c) {
        case '"': return string_part(at_, at_, true);
        case '\'': return single_quote();
        case '(': return open(Tok::LeftParen, 1);
        case '[': return open(Tok::LeftBracket, 1);
        case '{':
            // In a file of ":" blocks, only the braces of closures and catch are allowed outside brackets.
            if (open_.empty() && last() != Tok::KwCatch && last() != Tok::Pipe && last() != Tok::Equal) note_style(at_, false);
            return open(Tok::BlockStart, 1);
        case ')': case ']': case '}': return close(c);
        case '@': return symbol(Tok::At, 1);
        case ',': return symbol(Tok::Comma, 1);
        case ':': return symbol(Tok::Colon, 1);
        case ';': return symbol(Tok::Semicolon, 1);
        case '~': return symbol(Tok::Tilde, 1);
        case '+': return arithmetic(Tok::Plus, Tok::PlusEqual, Tok::PlusWrap, Tok::PlusWrapEqual);
        case '-':
            if (peek(1) == '>') return symbol(Tok::Arrow, 2);
            return arithmetic(Tok::Minus, Tok::MinusEqual, Tok::MinusWrap, Tok::MinusWrapEqual);
        case '*': return arithmetic(Tok::Star, Tok::StarEqual, Tok::StarWrap, Tok::StarWrapEqual);
        case '/': return with_equal(Tok::Slash, Tok::SlashEqual);
        case '%': return with_equal(Tok::Percent, Tok::PercentEqual);
        case '&': return with_equal(Tok::Amp, Tok::AmpEqual);
        case '|': return with_equal(Tok::Pipe, Tok::PipeEqual);
        case '^': return with_equal(Tok::Caret, Tok::CaretEqual);
        case '=': return with_equal(Tok::Equal, Tok::EqualEqual);
        case '!': return with_equal(Tok::Bang, Tok::BangEqual);
        case '?': return peek(1) == '?' ? symbol(Tok::QuestionQuestion, 2) : symbol(Tok::Question, 1);
        case '<':
            if (peek(1) == '<') return with_equal(Tok::ShiftLeft, Tok::ShiftLeftEqual, 2);
            return with_equal(space_ ? Tok::Less : Tok::TypeArgs, Tok::LessEqual);
        case '>':
            if (peek(1) == '>' && peek(2) == '=') return symbol(Tok::ShiftRightEqual, 3);
            return with_equal(Tok::Greater, Tok::GreaterEqual);
        case '.':
            if (peek(1) == '{') return open(Tok::FieldsStart, 2);
            return peek(1) == '.' ? symbol(Tok::DotDot, 2) : symbol(Tok::Dot, 1);
        case '\n': case '\r':
            if (values_open_ > 0) return unclosed_value(); // skip_gap() stopped at this line break
            break;
        case '#':
            diag_.report(msg("E0017"), span(at_, at_ + 1)).fix(span(at_, at_ + 1), "//");
            line_comment();
            return;
        default: break;
        }
        if (!is_ascii(c)) return word();
        const std::uint32_t start = at_;
        ++at_;
        diag_.report(msg("E0021"), span(start, at_), {text_of(start, at_)});
        put(Tok::Error, start, at_);
    }

    void finish() {
        space_ = false;
        if (values_open_ > 0) unclosed_value();
        if (!open_.empty()) {
            report_unclosed(open_.back(), span(size_, size_), 0);
            while (!open_.empty()) close_quietly();
        } else if (last() == Tok::Colon) {
            out_.tokens.back().kind = Tok::BlockStart;
            note_style(out_.tokens.back().start, true);
            empty_block(out_.tokens.back());
        }
        put_newline();
        while (indents_.size() > 1) {
            indents_.pop_back();
            put_block_end(last_end(), last_end());
        }
        if (!out_.tokens.empty()) put_newline();
        put(Tok::Eof, size_, size_);
    }

    struct Style {
        std::uint32_t at;
        bool colon;
    };

    std::string_view text_;
    std::uint32_t size_;
    FileId file_;
    Interner& names_;
    DiagnosticEngine& diag_;
    TokenList out_;

    std::uint32_t at_ = 0;
    std::uint32_t line_start_ = 0;
    std::uint32_t tab_columns_ = 0; // extra columns of the tabs in the current gap
    bool space_ = false;

    std::vector<Open> open_;
    std::uint32_t values_open_ = 0; // how many of open_ are a { in a text
    std::uint32_t outer_value_ = 0;
    std::vector<std::uint32_t> indents_{0}; // columns of the open ":" blocks
    std::optional<std::uint32_t> forgiven_; // a wrong indentation that was already reported
    std::optional<Style> style_;
    bool style_reported_ = false;
    Diagnostic* first_tab_ = nullptr;
};

} // namespace

TokenList lex(const SourceManager& sources, FileId file, Interner& names, DiagnosticEngine& diag) {
    return Lexer(sources, file, names, diag).run();
}

} // namespace gijk
