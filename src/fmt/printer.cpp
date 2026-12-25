#include "fmt/printer.hpp"

#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace gijk {
namespace {

constexpr std::uint32_t kIndent = 4;

// Something that starts on a line of its own.
struct Start {
    std::uint32_t at;
    bool blank_before; // a blank line must come before it
};

bool is_one_line_declaration(const Ast& ast, NodeIdx n) {
    if (ast.kind(n) == NodeKind::Import || ast.kind(n) == NodeKind::Const) return true;
    return ast.kind(n) == NodeKind::Extern && ast.kind(ast.child(n, 2)) == NodeKind::FnSig && ast.child(n, 3) == kNoNode;
}

bool needs_blank_between(const Ast& ast, NodeKind parent, NodeIdx a, NodeIdx b) {
    if (parent == NodeKind::File) return ast.kind(a) != ast.kind(b) || !is_one_line_declaration(ast, a) || !is_one_line_declaration(ast, b);
    return parent == NodeKind::Members && (ast.kind(a) == NodeKind::Fn || ast.kind(b) == NodeKind::Fn);
}

struct Lines {
    std::vector<Start> starts;                // sorted
    std::vector<std::uint32_t> attribute_ends; // sorted
};

Lines find_lines(const Ast& ast) {
    Lines lines;
    for (NodeIdx n = 1; n < ast.size(); ++n) {
        const NodeKind kind = ast.kind(n);
        if (kind == NodeKind::Attribute) lines.attribute_ends.push_back(ast.span(n).end);
        const bool list = kind == NodeKind::File || kind == NodeKind::Members || kind == NodeKind::Cases ||
                          kind == NodeKind::Signatures || kind == NodeKind::Block || kind == NodeKind::Match;
        if (!list) continue;
        const auto children = ast.children(n);
        const std::size_t first = kind == NodeKind::Match ? 1 : 0; // after the value come the arms
        for (std::size_t i = first; i < children.size(); ++i)
            lines.starts.push_back({ast.span(children[i]).start,
                                    i > first && needs_blank_between(ast, kind, children[i - 1], children[i])});
    }
    std::sort(lines.starts.begin(), lines.starts.end(), [](const Start& a, const Start& b) { return a.at < b.at; });
    std::sort(lines.attribute_ends.begin(), lines.attribute_ends.end());
    return lines;
}

class Printer {
public:
    Printer(std::string_view text, const TokenList& list, const Ast& ast)
        : text_(text), tokens_(list.tokens), comments_(list.comments), lines_(find_lines(ast)) {}

    std::string run() {
        const std::size_t newline = text_.find('\n');
        if (newline != std::string_view::npos && newline > 0 && text_[newline - 1] == '\r') newline_ = "\r\n";
        choose_styles();
        out_.reserve(text_.size() + text_.size() / 8);
        nesting_.push_back({Group::File, 0, 0, 0, false});
        for (at_ = 0; at_ < tokens_.size(); ++at_) step();
        if (!out_.empty()) out_ += newline_;
        return std::move(out_);
    }

private:
    enum class Group : std::uint8_t {
        File,
        Indented,    // ":" and the lines below it
        Braces,      // "{", lines, "}"
        OneLine,     // "{ x }"
        Brackets,    // ( ) [ ] .{ } < > and the names of a closure
        ClosureNames,
        TypeArgs,
        TextValue,   // {x} in a text
    };

    struct Nest {
        Group group;
        std::uint32_t inside; // indentation of the lines in it
        std::uint32_t closer; // indentation of the line that closes it
        std::uint32_t column; // Indented: where its lines began in the old text
        bool one_line;        // Indented: it was "{ x }"
    };

    static bool holds_lines(Group g) { return g == Group::File || g == Group::Indented || g == Group::Braces || g == Group::OneLine; }

    // ---- ":" or "{ }" ----

    static bool opens(Tok t) {
        return t == Tok::LeftParen || t == Tok::LeftBracket || t == Tok::FieldsStart || t == Tok::StringHead;
    }
    static bool closes(Tok t) {
        return t == Tok::RightParen || t == Tok::RightBracket || t == Tok::FieldsEnd || t == Tok::StringTail;
    }

    // A block becomes ":" unless it is inside brackets, or something follows it on its line.
    void choose_styles() {
        std::vector<std::size_t> open;
        end_of_.assign(tokens_.size(), 0);
        for (std::size_t i = 0; i < tokens_.size(); ++i) {
            if (tokens_[i].kind == Tok::BlockStart) open.push_back(i);
            if (tokens_[i].kind == Tok::BlockEnd) {
                end_of_[open.back()] = i;
                open.pop_back();
            }
        }

        braces_.assign(tokens_.size(), false);
        std::vector<bool> inside_brackets{false};
        for (std::size_t i = 0; i < tokens_.size(); ++i) {
            const Tok t = tokens_[i].kind;
            if (t == Tok::BlockStart) {
                braces_[i] = inside_brackets.back() || !ends_line(end_of_[i]);
                // Outside brackets, only the blocks of catch and closures may differ from the rest of the file.
                if (braces_[i] && !inside_brackets.back() && tokens_[i - 1].kind != Tok::KwCatch && tokens_[i - 1].kind != Tok::Pipe) {
                    std::fill(braces_.begin(), braces_.end(), true);
                    return;
                }
                inside_brackets.push_back(braces_[i]);
            } else if (opens(t)) {
                inside_brackets.push_back(true);
            } else if (closes(t) || t == Tok::BlockEnd) {
                inside_brackets.pop_back();
            }
        }
    }

    bool ends_line(std::size_t block_end) const {
        const Token& next = tokens_[block_end + 1];
        return next.kind == Tok::Newline || next.kind == Tok::BlockEnd || next.kind == Tok::Eof || next.kind == Tok::KwElse ||
               is_start(next.start);
    }

    bool is_start(std::uint32_t at) const {
        const auto found = std::lower_bound(lines_.starts.begin(), lines_.starts.end(), at,
                                            [](const Start& s, std::uint32_t x) { return s.at < x; });
        return found != lines_.starts.end() && found->at == at;
    }

    // ---- The old text ----

    // Line breaks between the last thing that was handled and `at`.
    std::ptrdiff_t breaks_before(std::uint32_t at) const {
        return std::count(text_.begin() + last_end_, text_.begin() + at, '\n');
    }

    std::uint32_t column_of(std::uint32_t at) const {
        const std::size_t newline = at == 0 ? std::string_view::npos : text_.rfind('\n', at - 1);
        return at - static_cast<std::uint32_t>(newline + 1); // npos + 1 is 0
    }

    // Where the first line of a block begins: at its first token, or at a comment before that on the same line.
    std::uint32_t block_column(std::size_t block_start) const {
        std::uint32_t at = tokens_[block_start + 1].start;
        for (std::size_t c = next_comment_after(at); c-- > 0 && comments_[c].start >= tokens_[block_start].end;) {
            if (text_.substr(comments_[c].end, at - comments_[c].end).find('\n') != std::string_view::npos) break;
            at = comments_[c].start;
        }
        return column_of(at);
    }

    std::size_t next_comment_after(std::uint32_t at) const {
        const auto found = std::lower_bound(comments_.begin() + static_cast<std::ptrdiff_t>(comment_), comments_.end(), at,
                                            [](const Comment& c, std::uint32_t x) { return c.start < x; });
        return static_cast<std::size_t>(found - comments_.begin());
    }

    bool comment_before(std::uint32_t at) const { return comment_ < comments_.size() && comments_[comment_].start < at; }

    // ---- One token ----

    void step() {
        const Token& t = tokens_[at_];
        if (t.kind == Tok::Newline) return;
        if (t.kind == Tok::BlockEnd) {
            if (nesting_.back().group != Group::Indented) return token(t);
            if (t.start == t.end) ++ended_; // comments decide where it ends, in comments()
            else end_brace(t);
            return;
        }
        token(t);
    }

    // A "}" that is not written.
    void end_brace(const Token& t) {
        comments(t);
        last_end_ = t.end;
        // A comment behind it stays with the block, on its last line or below that.
        while (comment_before(next_written()) && breaks_before(comments_[comment_].start) == 0) {
            const Comment& c = comments_[comment_++];
            if (!nesting_.back().one_line) line_break(nesting_.back().inside, false);
            comment(c);
        }
        nesting_.pop_back();
        after_block_ = true;
    }

    std::uint32_t size() const { return static_cast<std::uint32_t>(text_.size()); }

    // The start of the next token that is in the file.
    std::uint32_t next_written() const {
        std::size_t i = at_ + 1;
        while (tokens_[i].start == tokens_[i].end && tokens_[i].kind != Tok::Eof) ++i;
        return tokens_[i].kind == Tok::Eof ? size() : tokens_[i].start;
    }

    void token(const Token& t) {
        while (start_ < lines_.starts.size() && lines_.starts[start_].at < t.start) ++start_;
        const bool real = t.kind != Tok::BlockEnd && t.kind != Tok::Eof;
        const bool starts = real && start_ < lines_.starts.size() && lines_.starts[start_].at == t.start;
        const bool in_lines = nesting_.back().group != Group::OneLine;
        const bool after_attribute = real && nesting_.back().group == Group::File && is_attribute_end(last_token_end_);
        const bool ends_braces = t.kind == Tok::BlockEnd && in_lines;
        const bool else_line = t.kind == Tok::KwElse && (after_block_ || ended_ > 0);
        const bool own_line = in_lines && (starts || after_attribute || ends_braces || else_line);

        own_level_ = own_line || t.kind == Tok::KwElse;
        must_blank_ = own_line && starts && lines_.starts[start_].blank_before;
        comments(t);
        for (; ended_ > 0; --ended_) nesting_.pop_back();
        if (t.kind == Tok::Eof) return;

        if (!out_.empty()) {
            const auto breaks = breaks_before(t.start);
            const bool stays = t.kind == Tok::BlockEnd || t.kind == Tok::KwElse; // "}" and "} else" decide for themselves
            if (after_line_comment_ || (own_line && !after_own_comment(breaks)) || (breaks > 0 && !stays)) {
                const bool never_blank = after_opener() || is_closer(t) || t.kind == Tok::KwElse || (after_attribute && last_is_token_);
                line_break(indentation(t), !never_blank && (breaks > 1 || must_blank_));
            } else if (space_before(t)) {
                out_ += ' ';
            }
        }
        write(t);
        last_end_ = last_token_end_ = t.end;
        last_is_token_ = true;
        after_line_comment_ = after_block_ = comment_starts_line_ = false;
    }

    bool after_opener() const { return last_opens_ && last_is_token_; }

    bool is_attribute_end(std::uint32_t at) const {
        return std::binary_search(lines_.attribute_ends.begin(), lines_.attribute_ends.end(), at);
    }

    // "/* why */ x = 1": the comment already began the line.
    bool after_own_comment(std::ptrdiff_t breaks) const { return !last_is_token_ && comment_starts_line_ && breaks == 0; }

    bool is_one_line(std::size_t block_start) const {
        const std::uint32_t from = tokens_[block_start].start, to = tokens_[end_of_[block_start]].start;
        return text_.substr(from, to - from).find('\n') == std::string_view::npos;
    }

    bool is_closer(const Token& t) const {
        return closes(t.kind) || t.kind == Tok::BlockEnd || (t.kind == Tok::Greater && nesting_.back().group == Group::TypeArgs) ||
               (t.kind == Tok::Pipe && nesting_.back().group == Group::ClosureNames);
    }

    // Of a line that begins with `t`.
    std::uint32_t indentation(const Token& t) const {
        const Nest& n = nesting_.back();
        if (is_closer(t)) return n.closer;
        const bool new_item = !holds_lines(n.group) && (last_opens_ || last_ == Tok::Comma);
        return n.inside + (own_level_ || new_item ? 0 : kIndent);
    }

    // ---- Comments ----

    // Writes the comments before `t`.
    void comments(const Token& t) {
        const std::uint32_t until = t.kind == Tok::Eof ? size() : t.start;
        while (comment_before(until)) {
            const Comment& c = comments_[comment_];
            const auto breaks = breaks_before(c.start);
            const bool own_line = breaks > 0 || out_.empty();
            if (own_line) {
                // The column tells which block it belongs to.
                for (; ended_ > 0 && column_of(c.start) < nesting_.back().column; --ended_) nesting_.pop_back();
                if (!out_.empty()) {
                    const bool inside = is_closer(t) || t.kind == Tok::Eof || ended_ > 0;
                    const std::uint32_t indent = inside ? nesting_.back().inside : indentation(t);
                    bool blank = breaks > 1;
                    if (must_blank_ && ended_ == 0) {
                        blank = blank || !blank_ahead(t);
                        must_blank_ = false;
                    }
                    line_break(indent, blank && !after_opener());
                }
                comment_starts_line_ = true;
            }
            ++comment_;
            comment(c);
        }
    }

    // Is there a blank line between the next comment and `t`?
    bool blank_ahead(const Token& t) const {
        std::uint32_t end = comments_[comment_].end;
        for (std::size_t i = comment_ + 1;; ++i) {
            const bool last = i == comments_.size() || comments_[i].start > t.start;
            const std::uint32_t next = last ? t.start : comments_[i].start;
            if (std::count(text_.begin() + end, text_.begin() + next, '\n') > 1) return true;
            if (last) return false;
            end = comments_[i].end;
        }
    }

    void comment(const Comment& c) {
        std::string_view all = text_.substr(c.start, c.end - c.start);
        const bool line = all.starts_with("//");
        if (line)
            while (all.ends_with(' ') || all.ends_with('\t') || all.ends_with('\r')) all.remove_suffix(1);
        const bool in_bracket = after_opener() && last_ != Tok::BlockStart && last_ != Tok::FieldsStart;
        if (!at_line_start() && !in_bracket) out_ += line ? "  " : " ";
        out_ += all;
        last_end_ = c.end;
        last_is_token_ = false;
        after_line_comment_ = line;
        after_block_ = false;
    }

    // ---- Spaces ----

    // Can a value end with the last token? Then "-" is minus and "|" is an operator.
    bool after_value() const {
        switch (last_) {
        case Tok::Ident: case Tok::Number: case Tok::String: case Tok::StringTail: case Tok::RawString: case Tok::KwTrue:
        case Tok::KwFalse: case Tok::KwNone: case Tok::RightParen: case Tok::RightBracket: case Tok::FieldsEnd:
        case Tok::BlockEnd:
            return true;
        case Tok::Greater: return last_closes_;
        default: return false;
        }
    }

    bool space_before(const Token& t) const {
        if (!last_is_token_) return t.kind != Tok::Comma && t.kind != Tok::RightParen && t.kind != Tok::RightBracket;
        const Group group = nesting_.back().group;
        if (last_ == Tok::FieldsStart) return t.kind != Tok::FieldsEnd;
        if (last_ == Tok::BlockStart || t.kind == Tok::BlockEnd) return true;
        if (last_opens_ || last_prefix_ || last_ == Tok::Dot || last_ == Tok::At) return false;
        if (last_ == Tok::DotDot) return t.kind == Tok::FieldsStart;
        switch (t.kind) {
        case Tok::RightParen: case Tok::RightBracket: case Tok::Comma: case Tok::Colon: case Tok::Semicolon:
        case Tok::DotDot: case Tok::StringMiddle: case Tok::StringTail: case Tok::TypeArgs:
            return false;
        case Tok::Dot: return last_ == Tok::Number && t.space_before; // "1 .e" is not the number "1.e"
        case Tok::BlockStart: return braces_[at_];
        case Tok::LeftParen: return !(after_value() || last_ == Tok::KwFn) || statement_here(t);
        case Tok::LeftBracket: case Tok::FieldsStart: return !after_value() || statement_here(t);
        case Tok::Greater:
            if (group == Group::TypeArgs) return false;
            return !(last_ == Tok::Greater && !last_closes_ && !t.space_before); // ">>"
        case Tok::Pipe: return group != Group::ClosureNames;
        default: return true;
        }
    }

    bool statement_here(const Token& t) const { return is_start(t.start); }

    // ---- Writing ----

    bool at_line_start() const { return out_.size() == line_text_; }

    void line_break(std::uint32_t indent, bool blank) {
        out_ += newline_;
        if (blank) out_ += newline_;
        out_.append(indent, ' ');
        line_text_ = out_.size();
        indent_ = indent;
    }

    void open(Group group) { nesting_.push_back({group, indent_ + kIndent, indent_, 0, false}); }

    void write(const Token& t) {
        last_prefix_ = t.kind == Tok::Tilde || t.kind == Tok::Question || (t.kind == Tok::Minus && !after_value());
        last_opens_ = last_closes_ = false;
        const Group group = nesting_.back().group;
        if (t.kind == Tok::BlockStart) {
            last_opens_ = true;
            out_ += braces_[at_] ? '{' : ':';
            if (!braces_[at_]) {
                nesting_.push_back({Group::Indented, nesting_.back().inside + kIndent, 0, block_column(at_), is_one_line(at_)});
            } else {
                open(is_one_line(at_) ? Group::OneLine : Group::Braces);
            }
            last_ = t.kind;
            return;
        }
        if (is_closer(t)) {
            last_closes_ = true;
            nesting_.pop_back();
        } else if (t.kind == Tok::StringHead) {
            last_opens_ = true;
            open(Group::TextValue);
        } else if (t.kind == Tok::StringMiddle) {
            last_opens_ = true;
        } else if (opens(t.kind)) {
            last_opens_ = true;
            open(Group::Brackets);
        } else if (t.kind == Tok::TypeArgs) {
            last_opens_ = true;
            open(Group::TypeArgs);
        } else if (t.kind == Tok::Pipe && !after_value() && group != Group::ClosureNames) {
            last_opens_ = true;
            open(Group::ClosureNames);
        }
        out_ += text_.substr(t.start, t.end - t.start);
        last_ = t.kind;
    }

    std::string_view text_;
    const std::vector<Token>& tokens_;
    const std::vector<Comment>& comments_;
    const Lines lines_;
    std::string_view newline_ = "\n";

    std::vector<std::size_t> end_of_; // of every BlockStart, its BlockEnd
    std::vector<bool> braces_;        // of every BlockStart, whether it is written "{"

    std::string out_;
    std::vector<Nest> nesting_;
    std::size_t at_ = 0;
    std::size_t start_ = 0;       // in lines_.starts
    std::size_t comment_ = 0;     // the next one
    std::size_t ended_ = 0;       // indented blocks that are over, but not left yet
    std::size_t line_text_ = 0;   // where the text of the current line begins in out_
    std::uint32_t indent_ = 0;    // of the current line
    std::uint32_t last_end_ = 0;  // in the old text: the end of the last token or comment
    std::uint32_t last_token_end_ = 0;

    Tok last_ = Tok::Eof; // the last token written
    bool last_opens_ = false;
    bool last_closes_ = false;
    bool last_prefix_ = false; // "-" in "-x"
    bool last_is_token_ = true; // not a comment
    bool after_line_comment_ = false;
    bool after_block_ = false; // a "}" was left out
    bool comment_starts_line_ = false;
    bool own_level_ = false;  // the current token is not the continuation of a line
    bool must_blank_ = false;
};

std::vector<std::string_view> comment_texts(std::string_view text, const TokenList& list) {
    std::vector<std::string_view> all;
    for (const Comment& c : list.comments) {
        std::string_view one = text.substr(c.start, c.end - c.start);
        while (one.ends_with(' ') || one.ends_with('\t') || one.ends_with('\r')) one.remove_suffix(1);
        all.push_back(one);
    }
    return all;
}

} // namespace

std::string print(std::string_view text, const TokenList& tokens, const Ast& ast) { return Printer(text, tokens, ast).run(); }

std::optional<std::string> format(const SourceManager& sources, FileId file, Interner& names, DiagnosticEngine& diag) {
    const std::size_t errors = diag.error_count();
    const std::string_view text = sources.file(file).text();
    const TokenList tokens = lex(sources, file, names, diag);
    const Ast ast = parse(sources, file, tokens, diag);
    if (diag.error_count() != errors) return std::nullopt;
    std::string result = print(text, tokens, ast);

    SourceManager again;
    DiagnosticEngine problems(again);
    const auto copy = again.add(std::string(sources.file(file).name()), result);
    if (copy) {
        const TokenList new_tokens = lex(again, *copy, names, problems);
        const Ast new_ast = parse(again, *copy, new_tokens, problems);
        if (!problems.has_errors() && same_tree(ast, text, new_ast, result) &&
            comment_texts(text, tokens) == comment_texts(result, new_tokens))
            return result;
    }
    diag.report(msg("E0901"), {file, 0, 0});
    return std::nullopt;
}

} // namespace gijk
