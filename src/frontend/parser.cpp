#include "frontend/parser.hpp"

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gijk {
namespace {

// How tightly an operator binds, loosest first. 0 is not an operator between two values.
constexpr int kComparison = 3;
constexpr int kRange = 8;
constexpr int kTightest = 10;

constexpr int precedence(Tok t) {
    switch (t) {
    case Tok::KwOr: return 1;
    case Tok::KwAnd: return 2;
    case Tok::EqualEqual: case Tok::BangEqual: case Tok::Less: case Tok::LessEqual: case Tok::Greater:
    case Tok::GreaterEqual: return kComparison;
    case Tok::Pipe: return 4;
    case Tok::Caret: return 5;
    case Tok::Amp: return 6;
    case Tok::ShiftLeft: case Tok::ShiftRight: return 7;
    case Tok::DotDot: return kRange;
    case Tok::Plus: case Tok::Minus: case Tok::PlusWrap: case Tok::MinusWrap: return 9;
    case Tok::Star: case Tok::Slash: case Tok::Percent: case Tok::StarWrap: return kTightest;
    default: return 0;
    }
}

constexpr bool is_unary(Tok t) {
    return t == Tok::Minus || t == Tok::KwNot || t == Tok::Tilde || t == Tok::KwTry || t == Tok::KwView ||
           t == Tok::KwInout || t == Tok::KwComptime;
}

// Words from other languages where Gijk has its own.
struct ForeignWord {
    std::string_view word, gijk;
};
constexpr ForeignWord kForeignDeclarations[] = {{"def", "fn"},       {"func", "fn"},     {"function", "fn"},
                                                {"class", "struct"}, {"interface", "contract"}, {"const", "let"}};
constexpr ForeignWord kForeignStatements[] = {{"elif", "else if"}, {"const", "let"}, {"switch", "match"}};

class Parser {
public:
    Parser(const SourceManager& sources, FileId file, const TokenList& tokens, DiagnosticEngine& diag)
        : source_(sources.file(file)), text_(source_.text()), file_(file), tokens_(tokens.tokens), diag_(diag) {
        ast_.file = file;
        ast_.reserve(tokens_.size() + tokens_.size() / 2);
        heights_.reserve(tokens_.size() + tokens_.size() / 2);
        add(NodeKind::None, 0, 0, 0, 0, {});
    }

    Ast run() {
        const std::size_t mark = scratch_.size();
        skip_newlines();
        while (!at(Tok::Eof)) {
            const std::size_t before = at_;
            quiet_ = false;
            const NodeIdx d = declaration();
            if (d != kNoNode) scratch_.push_back(d);
            if (panic_) recover();
            if (at_ == before) ++at_; // a stray BlockEnd
            skip_newlines();
        }
        ast_.root = finish(NodeKind::File, 0, mark);
        return std::move(ast_);
    }

private:
    // ---- Tokens ----

    const Token& cur() const { return tokens_[at_]; }
    const Token& ahead(std::size_t n) const { return tokens_[std::min(at_ + n, tokens_.size() - 1)]; }
    const Token& before() const { return tokens_[at_ > 0 ? at_ - 1 : 0]; }
    bool at(Tok t) const { return cur().kind == t; }
    bool at_any(std::initializer_list<Tok> list) const {
        return std::find(list.begin(), list.end(), cur().kind) != list.end();
    }

    // Moves on if the token is `t`. After an error nothing matches, so every caller returns quickly.
    bool eat(Tok t) {
        if (panic_ || !at(t)) return false;
        ++at_;
        return true;
    }

    std::string_view text_of(const Token& t) const { return text_.substr(t.start, t.end - t.start); }
    Span span_of(const Token& t) const { return {file_, t.start, t.end}; }

    // How a message calls the token.
    std::string shown(const Token& t) const {
        switch (t.kind) {
        case Tok::Newline: return "the end of the line";
        case Tok::BlockEnd: return "the end of the block";
        case Tok::Eof: return "the end of the file";
        case Tok::StringHead: case Tok::String: case Tok::RawString: return "a text";
        case Tok::StringMiddle: case Tok::StringTail: return "`}`";
        default: return "`" + std::string(text_of(t)) + "`";
        }
    }

    // ---- Errors ----

    // Starts skipping to the next statement. Null when the mistake was already reported.
    Diagnostic* fail(const CodeInfo& info, Span where, std::vector<std::string> args = {}) {
        const Token& t = cur();
        const bool from_lexer =
            t.kind == Tok::Error || (t.start == t.end && (t.kind == Tok::RightParen || t.kind == Tok::RightBracket ||
                                                          t.kind == Tok::FieldsEnd || t.kind == Tok::StringTail));
        const bool silent = panic_ || quiet_ || from_lexer;
        panic_ = true;
        return silent ? nullptr : &diag_.report(info, where, std::move(args));
    }

    void expected(std::string_view what) {
        const Token& t = cur();
        if (is_reserved_word(t.kind) && what == "a name")
            fail(msg("E0104"), span_of(t), {std::string(text_of(t))});
        else
            fail(msg("E0101"), span_of(t), {std::string(what), shown(t)});
    }

    void need(Tok t, std::string_view what) {
        if (!eat(t) && !panic_) expected(what);
    }

    // Reports a mistake that is easy to see through, and goes on as if it were corrected.
    Diagnostic* mistake(const CodeInfo& info, Span where, std::vector<std::string> args = {}) {
        return panic_ || quiet_ ? nullptr : &diag_.report(info, where, std::move(args));
    }

    // Skips to the end of the statement. Blocks inside it are skipped as a whole.
    void recover() {
        std::uint32_t depth = 0;
        for (;; ++at_) {
            const Tok t = cur().kind;
            if (t == Tok::Eof || (depth == 0 && (t == Tok::Newline || t == Tok::BlockEnd))) break;
            if (t == Tok::BlockStart) ++depth;
            if (t == Tok::BlockEnd) --depth;
        }
        panic_ = false;
    }

    // After a mistake in "if ...", "fn ..." and so on: finds the block, so that its lines are still checked.
    bool find_block() {
        for (std::size_t i = at_;; ++i) {
            const Tok t = tokens_[i].kind;
            if (t == Tok::Newline || t == Tok::BlockEnd || t == Tok::Eof) return false;
            if (t == Tok::BlockStart) {
                at_ = i;
                panic_ = false;
                return true;
            }
        }
    }

    void skip_newlines() {
        while (!panic_ && at(Tok::Newline)) ++at_;
    }

    void end_of_statement() {
        if (panic_ || eat(Tok::Newline) || at(Tok::BlockEnd) || at(Tok::Eof)) return;
        const Token& t = cur();
        if (t.kind == Tok::Semicolon) {
            if (Diagnostic* d = mistake(msg("E0110"), span_of(t))) d->fix(span_of(t), "");
            ++at_;
            if (!at(Tok::Newline) && !at(Tok::BlockEnd) && !at(Tok::Eof)) panic_ = true;
            else eat(Tok::Newline);
        } else if (space_before_call()) {
        } else if (is_assignment(t.kind)) {
            fail(msg("E0111"), span_of(t));
        } else {
            fail(msg("E0109"), span_of(t), {shown(t)});
        }
    }

    // "print (x)"
    bool space_before_call() {
        const Token& t = cur();
        if (t.kind != Tok::LeftParen || before().kind != Tok::Ident) return false;
        if (Diagnostic* d = fail(msg("E0108"), span_of(t))) d->fix({file_, before().end, t.start}, "");
        return true;
    }

    // ---- Nodes ----

    NodeIdx add(NodeKind kind, std::uint32_t start, std::uint32_t end, std::uint32_t data, std::uint8_t flags,
                std::span<const NodeIdx> children) {
        std::uint32_t height = 0;
        for (const NodeIdx c : children) height = std::max<std::uint32_t>(height, heights_[c]);
        ++height;
        if (height > kMaxDepth) { // a long chain such as a + b + c + ... grows without recursion
            too_deep();
            if (kind != NodeKind::File) kind = NodeKind::Error; // the root is always a File
            children = {};
            data = 0;
            flags = 0;
            height = 1;
        }
        heights_.push_back(static_cast<std::uint16_t>(height));
        return ast_.add(kind, start, end, data, flags, children);
    }

    std::uint32_t end_of_last() const { return at_ > 0 ? tokens_[at_ - 1].end : 0; }

    NodeIdx node(NodeKind kind, std::uint32_t start, std::initializer_list<NodeIdx> children, std::uint32_t data = 0,
                 std::uint8_t flags = 0) {
        return add(kind, start, std::max(start, end_of_last()), data, flags, {children.begin(), children.size()});
    }

    // Takes the children that were pushed on scratch_ since `mark`.
    NodeIdx finish(NodeKind kind, std::uint32_t start, std::size_t mark, std::uint8_t flags = 0) {
        const NodeIdx n = add(kind, start, std::max(start, end_of_last()), 0, flags,
                              std::span<const NodeIdx>(scratch_).subspan(mark));
        scratch_.resize(mark);
        return n;
    }

    NodeIdx leaf(NodeKind kind, std::uint32_t data = 0) {
        const Token& t = cur();
        ++at_;
        return add(kind, t.start, t.end, data, 0, {});
    }

    NodeIdx error_node() { return add(NodeKind::Error, cur().start, cur().start, 0, 0, {}); }

    std::uint32_t start_of(NodeIdx n) const { return ast_.span(n).start; }

    // ---- Depth ----

    void too_deep() {
        if (!too_deep_reported_) fail(msg("E0114"), span_of(cur()), {std::to_string(kMaxDepth)});
        too_deep_reported_ = true;
        panic_ = true;
    }

    // Every way back into the same function passes one of these.
    class Nested {
    public:
        explicit Nested(Parser& p) : p_(p), ok_(p.depth_ < kMaxDepth) {
            if (ok_) ++p_.depth_;
            else p_.too_deep();
        }
        Nested(const Nested&) = delete;
        Nested& operator=(const Nested&) = delete;
        ~Nested() {
            if (ok_) --p_.depth_;
        }
        explicit operator bool() const { return ok_; }

    private:
        Parser& p_;
        bool ok_;
    };

    // ---- Lists ----

    // item { "," item } [ "," ] up to `end`, which is not eaten. Pushes the items on scratch_.
    template <class Item>
    void items(Tok end, Item item) {
        while (!panic_ && !at(end)) {
            scratch_.push_back(item());
            if (!eat(Tok::Comma)) return;
        }
    }

    // The same, but at least one.
    template <class Item>
    void some_items(Tok end, std::string_view what, Item item) {
        if (!panic_ && at(end)) return expected(what);
        items(end, item);
    }

    // item { "," item }, with nothing that marks the end.
    template <class Item>
    void items_here(Item item) {
        do scratch_.push_back(item());
        while (eat(Tok::Comma));
    }

    NodeIdx name() {
        if (panic_) return error_node();
        if (at(Tok::Ident)) return leaf(NodeKind::Name, static_cast<std::uint32_t>(cur().name));
        expected("a name");
        return error_node();
    }

    NodeIdx path() {
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        do scratch_.push_back(name());
        while (eat(Tok::Dot));
        return finish(NodeKind::Path, start, mark);
    }

    // ---- Blocks ----

    template <class Item>
    NodeIdx block_of(NodeKind kind, Item item) {
        if (panic_ && !find_block()) return error_node();
        const std::uint32_t start = cur().start;
        if (!at(Tok::BlockStart)) {
            missing_block();
            if (panic_) return error_node();
        }
        ++at_;
        const std::size_t mark = scratch_.size();
        const bool was_quiet = std::exchange(quiet_, false);
        if (at(Tok::BlockEnd)) {
            // An end that is not in the file means the lexer already reported the "{".
            if (cur().end > cur().start) mistake(msg("E0112"), {file_, start, cur().end});
            scratch_.push_back(error_node());
        }
        while (!at(Tok::BlockEnd) && !at(Tok::Eof)) {
            quiet_ = false;
            scratch_.push_back(item());
            if (panic_) recover();
            skip_newlines();
        }
        quiet_ = was_quiet;
        ++at_; // the lexer gives every BlockStart its BlockEnd
        return finish(kind, start, mark);
    }

    void missing_block() {
        const Token& t = cur();
        if (t.kind == Tok::Newline && ahead(1).kind == Tok::BlockStart) {
            mistake(msg("E0126"), span_of(ahead(1)));
            ++at_; // go on with the block
        } else if (t.kind == Tok::Newline || t.kind == Tok::Eof) {
            if (Diagnostic* d = fail(msg("E0102"), {file_, end_of_last(), end_of_last()}))
                d->fix({file_, end_of_last(), end_of_last()}, ":");
        } else if (t.kind == Tok::Colon) {
            fail(msg("E0103"), span_of(t));
        } else if (t.kind == Tok::Equal) {
            if (Diagnostic* d = fail(msg("E0113"), span_of(t))) d->fix(span_of(t), "==");
            find_block();
        } else {
            if (!space_before_call()) expected("`:` and a new line");
            find_block();
        }
    }

    NodeIdx block() {
        return block_of(NodeKind::Block, [&] { return statement(); });
    }

    // ---- Declarations ----

    NodeIdx declaration() {
        const std::uint32_t start = cur().start;
        if (at(Tok::KwImport)) {
            ++at_;
            const NodeIdx p = path();
            const NodeIdx n = node(NodeKind::Import, start, {p});
            end_of_statement();
            return n;
        }
        const NodeIdx attrs = attributes();
        const std::uint8_t pub = eat(Tok::KwPub) ? flag::Pub : std::uint8_t{0};
        foreign_word(kForeignDeclarations);
        if (panic_) return error_node();
        switch (cur().kind) {
        case Tok::KwFn: case Tok::KwComptime: return function(start, attrs, pub);
        case Tok::KwStruct: {
            ++at_;
            const NodeIdx n = name(), g = generics();
            const NodeIdx body = block_of(NodeKind::Members, [&] { return member(); });
            return node(NodeKind::Struct, start, {attrs, n, g, body}, 0, pub);
        }
        case Tok::KwEnum: {
            ++at_;
            const NodeIdx n = name(), g = generics();
            const NodeIdx body = block_of(NodeKind::Cases, [&] { return enum_case(); });
            return node(NodeKind::Enum, start, {attrs, n, g, body}, 0, pub);
        }
        case Tok::KwContract: {
            ++at_;
            const NodeIdx n = name(), g = generics();
            const NodeIdx body = signatures();
            return node(NodeKind::Contract, start, {attrs, n, g, body}, 0, pub);
        }
        case Tok::KwExtern: {
            ++at_;
            NodeIdx abi = kNoNode;
            if (at(Tok::String) || at(Tok::RawString)) abi = primary();
            else expected("a text such as \"C\"");
            if (at(Tok::KwFn)) {
                const NodeIdx s = signature();
                NodeIdx body = kNoNode;
                if (at(Tok::BlockStart) || panic_) body = block();
                else end_of_statement();
                return node(NodeKind::Extern, start, {attrs, abi, s, body}, 0, pub);
            }
            const NodeIdx body = signatures();
            return node(NodeKind::Extern, start, {attrs, abi, body, kNoNode}, 0, pub);
        }
        case Tok::KwLet: {
            ++at_;
            const NodeIdx n = name(), t = optional_type();
            need(Tok::Equal, "`=` and a value");
            const NodeIdx value = expression();
            const NodeIdx d = node(NodeKind::Const, start, {attrs, n, t, value}, 0, pub);
            end_of_statement();
            return d;
        }
        default:
            not_a_declaration(ast_.children(attrs).empty() && pub == 0);
            return error_node();
        }
    }

    void not_a_declaration(bool nothing_before) {
        if (at(Tok::KwFrom) && nothing_before) {
            fail(msg("E0117"), span_of(cur()));
        } else if (!nothing_before) {
            expected("a declaration such as `fn` or `struct`");
        } else if (statement_outside_reported_) {
            panic_ = true; // one message is enough for a whole script without main()
        } else {
            statement_outside_reported_ = true;
            fail(msg("E0105"), span_of(cur()));
        }
    }

    // Reads "def" as "fn" and so on, when a name follows it.
    template <std::size_t N>
    void foreign_word(const ForeignWord (&words)[N]) {
        if (panic_ || !at(Tok::Ident)) return;
        const Tok next = ahead(1).kind;
        if (next != Tok::Ident && !(next == Tok::LeftParen && ahead(1).space_before) && next != Tok::KwNot) return;
        for (const ForeignWord& w : words) {
            if (text_of(cur()) != w.word) continue;
            if (Diagnostic* d = fail(msg("E0116"), span_of(cur()), {std::string(w.word), std::string(w.gijk)}))
                d->fix(span_of(cur()), std::string(w.gijk));
            return;
        }
    }

    NodeIdx attributes() {
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        while (!panic_ && at(Tok::At)) {
            const std::uint32_t at_sign = cur().start;
            ++at_;
            const std::size_t inner = scratch_.size();
            scratch_.push_back(name());
            std::uint8_t parens = 0;
            if (eat(Tok::LeftParen)) {
                parens = flag::Parens;
                items(Tok::RightParen, [&] { return argument(); });
                need(Tok::RightParen, "`)` or `,`");
            }
            scratch_.push_back(finish(NodeKind::Attribute, at_sign, inner, parens));
            skip_newlines();
        }
        return finish(NodeKind::Attributes, start, mark);
    }

    NodeIdx function(std::uint32_t start, NodeIdx attrs, std::uint8_t flags) {
        if (eat(Tok::KwComptime)) flags |= flag::Comptime;
        const NodeIdx s = signature();
        const NodeIdx body = block();
        return node(NodeKind::Fn, start, {attrs, s, body}, 0, flags);
    }

    NodeIdx signature() {
        const std::uint32_t start = cur().start;
        need(Tok::KwFn, "`fn`");
        const NodeIdx n = name(), g = generics();
        need(Tok::LeftParen, "`(`");
        const std::uint32_t params_start = before().start;
        const std::size_t mark = scratch_.size();
        items(Tok::RightParen, [&] { return parameter(); });
        need(Tok::RightParen, "`)` or `,`");
        const NodeIdx params = finish(NodeKind::Params, params_start, mark);

        const NodeIdx result = eat(Tok::Arrow) ? type() : kNoNode;
        NodeIdx from = kNoNode;
        const std::uint32_t from_start = cur().start;
        if (eat(Tok::KwFrom)) {
            const std::size_t inner = scratch_.size();
            items_here([&] { return name(); });
            from = finish(NodeKind::From, from_start, inner);
        }
        const NodeIdx with = with_list();
        return node(NodeKind::FnSig, start, {n, g, params, result, from, with});
    }

    NodeIdx with_list() {
        const std::uint32_t start = cur().start;
        if (!eat(Tok::KwWith)) return kNoNode;
        const std::size_t mark = scratch_.size();
        items_here([&] { return path(); });
        return finish(NodeKind::With, start, mark);
    }

    NodeIdx signatures() {
        return block_of(NodeKind::Signatures, [&] {
            const NodeIdx s = signature();
            end_of_statement();
            return s;
        });
    }

    NodeIdx parameter() {
        const std::uint32_t start = cur().start;
        const std::uint8_t flags = eat(Tok::KwComptime) ? flag::Comptime : std::uint8_t{0};
        const NodeIdx n = name(), t = optional_type();
        return node(NodeKind::Param, start, {n, t}, 0, flags);
    }

    NodeIdx generics() {
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        if (eat(Tok::TypeArgs) || eat(Tok::Less)) {
            some_items(Tok::Greater, "a name", [&] { return generic_parameter(); });
            need(Tok::Greater, "`>` or `,`");
        }
        return finish(NodeKind::Generics, start, mark);
    }

    NodeIdx generic_parameter() {
        const std::uint32_t start = cur().start;
        if (eat(Tok::KwComptime)) {
            const NodeIdx n = name();
            need(Tok::Colon, "`:` and a type");
            const NodeIdx t = type();
            return node(NodeKind::GenericParam, start, {n, t}, 0, flag::Comptime);
        }
        const std::size_t mark = scratch_.size();
        scratch_.push_back(name());
        if (eat(Tok::Colon)) {
            do scratch_.push_back(path());
            while (eat(Tok::Plus));
        }
        return finish(NodeKind::GenericParam, start, mark);
    }

    // Is the "@" at the cursor written before a function? Reads over "@name", "@name(...)" and line ends.
    bool attribute_of_function() const {
        std::size_t i = at_;
        while (tokens_[i].kind == Tok::At && tokens_[i + 1].kind == Tok::Ident) {
            i += 2;
            if (tokens_[i].kind == Tok::LeftParen) {
                std::size_t open = 0;
                do {
                    if (tokens_[i].kind == Tok::LeftParen) ++open;
                    if (tokens_[i].kind == Tok::RightParen) --open;
                    ++i;
                } while (open > 0 && tokens_[i].kind != Tok::Eof);
            }
            while (tokens_[i].kind == Tok::Newline) ++i;
        }
        if (tokens_[i].kind == Tok::KwPub) ++i;
        return tokens_[i].kind == Tok::KwFn || tokens_[i].kind == Tok::KwComptime;
    }

    NodeIdx member() {
        const std::uint32_t start = cur().start;
        if (at(Tok::At)) {
            if (attribute_of_function()) fail(msg("E0129"), {file_, start, ahead(1).end}, {std::string(text_of(ahead(1)))});
            else fail(msg("E0115"), span_of(cur()));
            return error_node();
        }
        const std::uint8_t pub = eat(Tok::KwPub) ? flag::Pub : std::uint8_t{0};
        foreign_word(kForeignDeclarations);
        if (at(Tok::KwFn) || at(Tok::KwComptime)) return function(start, node(NodeKind::Attributes, start, {}), pub);
        const NodeIdx n = name();
        need(Tok::Colon, "`:` and a type");
        const NodeIdx t = type();
        const NodeIdx value = eat(Tok::Equal) ? expression() : kNoNode;
        const NodeIdx f = node(NodeKind::Field, start, {n, t, value}, 0, pub);
        end_of_statement();
        return f;
    }

    static bool starts_with_capital(std::string_view s) { return !s.empty() && s[0] >= 'A' && s[0] <= 'Z'; }

    NodeIdx enum_case() {
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        const Token first = cur();
        scratch_.push_back(name());
        if (!panic_ && !starts_with_capital(text_of(first)))
            mistake(msg("E0118"), span_of(first), {std::string(text_of(first))});
        if (eat(Tok::LeftParen)) {
            some_items(Tok::RightParen, "a name", [&] {
                const std::uint32_t field = cur().start;
                const NodeIdx n = name();
                need(Tok::Colon, "`:` and a type");
                const NodeIdx t = type();
                return node(NodeKind::Param, field, {n, t});
            });
            need(Tok::RightParen, "`)` or `,`");
        }
        const NodeIdx c = finish(NodeKind::Case, start, mark);
        end_of_statement();
        return c;
    }

    // ---- Types ----

    NodeIdx optional_type() { return eat(Tok::Colon) ? type() : kNoNode; }

    NodeIdx type() {
        const std::uint32_t start = cur().start;
        NodeIdx t = kNoNode;
        if (eat(Tok::Question)) t = node(NodeKind::OptionalType, start, {base_type()});
        else t = base_type();
        if (!eat(Tok::Bang)) return t;
        const Nested nested(*this);
        if (!nested) return error_node();
        const NodeIdx error = type();
        return node(NodeKind::ErrorType, start, {t, error});
    }

    NodeIdx base_type() {
        const Nested nested(*this);
        if (!nested) return error_node();
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        if (panic_) return error_node();
        switch (cur().kind) {
        case Tok::KwView: ++at_; return node(NodeKind::ViewType, start, {base_type()});
        case Tok::KwInout: ++at_; return node(NodeKind::InoutType, start, {base_type()});
        case Tok::KwAny: ++at_; return node(NodeKind::AnyType, start, {path()});
        case Tok::LeftBracket: {
            ++at_;
            const NodeIdx t = type();
            if (eat(Tok::Semicolon)) {
                const NodeIdx length = expression();
                need(Tok::RightBracket, "`]`");
                return node(NodeKind::ArrayType, start, {t, length});
            }
            need(Tok::RightBracket, "`]`");
            return node(NodeKind::SliceType, start, {t});
        }
        case Tok::LeftParen:
            ++at_;
            some_items(Tok::RightParen, "a type", [&] { return type(); });
            need(Tok::RightParen, "`)` or `,`");
            return finish(NodeKind::TupleType, start, mark);
        case Tok::KwFn: {
            ++at_;
            const std::uint32_t params_start = cur().start;
            need(Tok::LeftParen, "`(`");
            items(Tok::RightParen, [&] { return type(); });
            need(Tok::RightParen, "`)` or `,`");
            const NodeIdx params = finish(NodeKind::Types, params_start, mark);
            const NodeIdx result = eat(Tok::Arrow) ? type() : kNoNode;
            const NodeIdx with = with_list();
            return node(NodeKind::FnType, start, {params, result, with});
        }
        case Tok::Ident: {
            const NodeIdx p = path();
            const NodeIdx args = at(Tok::TypeArgs) ? type_arguments() : kNoNode;
            return node(NodeKind::NamedType, start, {p, args});
        }
        case Tok::Question:
            fail(msg("E0119"), span_of(cur()));
            return error_node();
        default: expected("a type"); return error_node();
        }
    }

    // `in_value` is set when "<" might have been meant as a comparison.
    NodeIdx type_arguments(bool in_value = false) {
        const Token open = cur();
        ++at_;
        const std::size_t mark = scratch_.size();
        // Look before reporting: "a<b:" is a comparison without spaces, not a type.
        const bool was_quiet = quiet_, was_too_deep = too_deep_reported_;
        if (in_value) quiet_ = true;
        some_items(Tok::Greater, "a type",
                   [&] { return at(Tok::Number) ? leaf(NodeKind::Number) : type(); });
        const bool closed = eat(Tok::Greater);
        quiet_ = was_quiet;
        if (!closed && !in_value) {
            need(Tok::Greater, "`>` or `,`");
        } else if (!closed) {
            panic_ = false;
            if (too_deep_reported_ != was_too_deep) {
                too_deep_reported_ = false; // nothing was shown yet
                too_deep();
            } else if (Diagnostic* d = fail(msg("E0107"), span_of(open))) {
                d->fix({file_, open.start, open.start}, " ");
                if (text_.substr(open.end, 1) != " ") d->fix({file_, open.end, open.end}, " ");
            }
        }
        return finish(NodeKind::TypeArgs, open.start, mark);
    }

    // ---- Statements ----

    NodeIdx statement() {
        const Nested nested(*this);
        if (!nested) return error_node();
        const std::uint32_t start = cur().start;
        foreign_word(kForeignStatements);
        if (panic_) {
            skip_block();
            return error_node();
        }
        switch (cur().kind) {
        case Tok::KwLet: case Tok::KwVar: {
            const NodeKind kind = at(Tok::KwLet) ? NodeKind::Let : NodeKind::Var;
            ++at_;
            const NodeIdx n = names(), t = optional_type();
            const NodeIdx value = eat(Tok::Equal) ? expression() : kNoNode;
            return ended(node(kind, start, {n, t, value}));
        }
        case Tok::KwRegion: {
            ++at_;
            const NodeIdx n = name(), body = block();
            return node(NodeKind::Region, start, {n, body});
        }
        case Tok::KwParallel: {
            ++at_;
            if (at(Tok::KwFor)) return for_loop(NodeKind::ParallelFor, start);
            return node(NodeKind::Parallel, start, {block()});
        }
        case Tok::KwIf: return if_statement();
        case Tok::KwWhile: {
            ++at_;
            const NodeIdx condition = expression(), body = block();
            return node(NodeKind::While, start, {condition, body});
        }
        case Tok::KwFor: return for_loop(NodeKind::For, start);
        case Tok::KwMatch: return match();
        case Tok::KwReturn: {
            ++at_;
            const NodeIdx value = at(Tok::Newline) || at(Tok::BlockEnd) || at(Tok::Eof) ? kNoNode : expression();
            return ended(node(NodeKind::Return, start, {value}));
        }
        case Tok::KwBreak: ++at_; return ended(node(NodeKind::Break, start, {}));
        case Tok::KwContinue: ++at_; return ended(node(NodeKind::Continue, start, {}));
        case Tok::At: fail(msg("E0115"), span_of(cur())); return error_node();
        case Tok::KwElse: fail(msg("E0120"), span_of(cur())); skip_block(); return error_node();
        default: break;
        }
        NodeIdx value = expression();
        if (!panic_ && is_assignment(cur().kind)) {
            const Tok op = cur().kind;
            ++at_;
            const NodeIdx right = expression();
            value = node(NodeKind::Assign, start, {value, right}, static_cast<std::uint32_t>(op));
        } else if (!panic_ && at(Tok::Colon) && ast_.kind(value) == NodeKind::Name) {
            if (Diagnostic* d = fail(msg("E0125"), ast_.span(value))) d->fix({file_, start, start}, "let ");
        }
        return ended(value);
    }

    NodeIdx ended(NodeIdx statement) {
        end_of_statement();
        return statement;
    }

    // Checks the lines of a block whose header is wrong, but keeps nothing of it.
    void skip_block() {
        if (find_block()) block();
        panic_ = true;
    }

    NodeIdx names() {
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        if (eat(Tok::LeftParen)) {
            some_items(Tok::RightParen, "a name", [&] { return name(); });
            need(Tok::RightParen, "`)` or `,`");
            return finish(NodeKind::Names, start, mark, flag::Parens);
        }
        scratch_.push_back(name());
        return finish(NodeKind::Names, start, mark);
    }

    NodeIdx for_loop(NodeKind kind, std::uint32_t start) {
        ++at_;
        const NodeIdx n = names();
        if (!panic_ && at(Tok::Comma)) names_without_parens(ast_.span(n).start);
        need(Tok::KwIn, "`in`");
        const NodeIdx value = expression();
        const NodeIdx body = block();
        return node(kind, start, {n, value, body});
    }

    // for a, b in ...
    void names_without_parens(std::uint32_t first) {
        Diagnostic* d = fail(msg("E0121"), span_of(cur()));
        std::size_t i = at_;
        while (tokens_[i].kind == Tok::Comma || tokens_[i].kind == Tok::Ident) ++i;
        if (d == nullptr) return;
        d->fix({file_, first, first}, "(").fix({file_, tokens_[i - 1].end, tokens_[i - 1].end}, ")");
    }

    NodeIdx if_statement() {
        // "else if" is a loop here, so a long chain does not use the stack. The tree is built from the end.
        struct Link {
            std::uint32_t start;
            NodeIdx condition, body;
        };
        std::vector<Link> links;
        NodeIdx last = kNoNode;
        for (;;) {
            const std::uint32_t start = cur().start;
            ++at_;
            const NodeIdx condition = expression();
            const NodeIdx body = block();
            links.push_back({start, condition, body});
            if (!eat(Tok::KwElse)) break;
            if (at(Tok::KwIf)) continue;
            last = block();
            break;
        }
        for (std::size_t i = links.size(); i-- > 0;)
            last = node(NodeKind::If, links[i].start, {links[i].condition, links[i].body, last});
        return last;
    }

    NodeIdx match() {
        const std::uint32_t start = cur().start;
        ++at_;
        const std::size_t mark = scratch_.size();
        scratch_.push_back(expression());
        const NodeIdx arms = block_of(NodeKind::Block, [&] { return arm(); });
        for (const NodeIdx a : ast_.children(arms)) scratch_.push_back(a);
        return finish(NodeKind::Match, start, mark);
    }

    NodeIdx arm() {
        const Nested nested(*this);
        if (!nested) return error_node();
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        items_here([&] { return pattern(); });
        const NodeIdx patterns = finish(NodeKind::Patterns, start, mark);
        const NodeIdx guard = eat(Tok::KwIf) ? expression() : kNoNode;
        if (eat(Tok::Arrow)) {
            if (at_any({Tok::KwReturn, Tok::KwBreak, Tok::KwContinue, Tok::KwLet, Tok::KwVar}))
                fail(msg("E0127"), span_of(cur()), {std::string(text_of(cur()))});
            const NodeIdx value = expression();
            return ended(node(NodeKind::Arm, start, {patterns, guard, value}));
        }
        if (!panic_ && !at(Tok::BlockStart) && !at(Tok::Colon)) expected("`->` and a value, or `:` and a new line");
        const NodeIdx body = block();
        return node(NodeKind::Arm, start, {patterns, guard, body});
    }

    NodeIdx pattern() {
        const std::uint32_t start = cur().start;
        if (panic_) return error_node();
        if (at_any({Tok::Number, Tok::String, Tok::StringHead, Tok::RawString, Tok::KwTrue, Tok::KwFalse, Tok::KwNone}))
            return primary();
        if (!at(Tok::Ident)) {
            expected("a value, a name or an enum case");
            return error_node();
        }
        const Token first = cur();
        const NodeIdx p = path();
        if (ast_.children(p).size() == 1 && !at(Tok::LeftParen)) return node(NodeKind::CasePattern, start, {p, kNoNode});
        // With a "." or "(" this can only be an enum case.
        const NodeIdx last = ast_.children(p).back();
        const Span s = ast_.span(last);
        const std::string_view word = text_.substr(s.start, s.end - s.start);
        if (!panic_ && !starts_with_capital(word)) mistake(msg("E0118"), s, {std::string(word)});
        NodeIdx bound = kNoNode;
        const std::uint32_t open = cur().start;
        if (eat(Tok::LeftParen)) {
            const std::size_t mark = scratch_.size();
            some_items(Tok::RightParen, "a name", [&] {
                const Token t = cur();
                const NodeIdx n = name();
                if (!panic_ && starts_with_capital(text_of(t)))
                    mistake(msg("E0122"), span_of(t), {std::string(text_of(t))});
                return n;
            });
            need(Tok::RightParen, "`)` or `,`");
            bound = finish(NodeKind::Names, open, mark, flag::Parens);
        }
        return node(NodeKind::CasePattern, first.start, {p, bound});
    }

    // ---- Expressions ----

    NodeIdx expression(bool open_range = false) {
        const Nested nested(*this);
        if (!nested) return error_node();
        const bool outer = std::exchange(open_range_, open_range);
        const std::uint32_t start = cur().start;
        NodeIdx value = binary();
        value = using_region(start, value);
        for (;;) {
            if (eat(Tok::QuestionQuestion)) {
                const std::uint32_t right_start = cur().start;
                NodeIdx right = kNoNode;
                if (eat(Tok::KwReturn)) {
                    const NodeIdx result = begins_value(cur().kind) ? expression() : kNoNode;
                    right = node(NodeKind::Return, right_start, {result});
                } else if (eat(Tok::KwBreak)) {
                    right = node(NodeKind::Break, right_start, {});
                } else if (eat(Tok::KwContinue)) {
                    right = node(NodeKind::Continue, right_start, {});
                } else {
                    right = binary();
                }
                value = node(NodeKind::Coalesce, start, {value, right});
            } else if (eat(Tok::KwCatch)) {
                NodeIdx n = kNoNode;
                if (eat(Tok::Pipe)) {
                    n = name();
                    need(Tok::Pipe, "`|`");
                }
                const NodeIdx handler = at(Tok::BlockStart) || panic_ ? block() : expression();
                value = node(NodeKind::Catch, start, {value, n, handler});
            } else {
                break;
            }
        }
        value = using_region(start, value);
        open_range_ = outer;
        return value;
    }

    NodeIdx using_region(std::uint32_t start, NodeIdx value) {
        if (!eat(Tok::KwUsing)) return value;
        const NodeIdx region = binary();
        return node(NodeKind::Using, start, {value, region});
    }

    static bool begins_value(Tok t) {
        switch (t) {
        case Tok::Ident: case Tok::Number: case Tok::String: case Tok::StringHead: case Tok::RawString: case Tok::KwTrue:
        case Tok::KwFalse: case Tok::KwNone: case Tok::LeftParen: case Tok::LeftBracket: case Tok::FieldsStart:
        case Tok::Pipe: case Tok::KwMatch: case Tok::Error:
            return true;
        default: return is_unary(t);
        }
    }

    // The operator at the cursor. ">>" is two tokens, and is one operator when they touch.
    Tok binary_operator() const {
        if (panic_) return Tok::Eof;
        if (at(Tok::Greater) && ahead(1).kind == Tok::Greater && !ahead(1).space_before) return Tok::ShiftRight;
        return cur().kind;
    }

    // Values joined by operators. Operators wait on a list instead of on the stack, so ten levels of
    // precedence cost no recursion.
    NodeIdx binary() {
        const std::size_t mark = waiting_.size();
        std::uint32_t start = cur().start;
        NodeIdx value = unary();
        for (;;) {
            const Tok op = binary_operator();
            const int level = precedence(op);
            bool compared = false;
            while (waiting_.size() > mark && waiting_.back().level >= level) {
                const Waiting w = waiting_.back();
                waiting_.pop_back();
                compared = w.level == kComparison;
                if (compared) not_before_comparison(w.left);
                start = w.start;
                value = w.op == Tok::DotDot ? node(NodeKind::Range, start, {w.left, value})
                                            : node(NodeKind::Binary, start, {w.left, value}, static_cast<std::uint32_t>(w.op));
            }
            if (level == 0) return value;
            if (level == kComparison && compared) {
                fail(msg("E0106"), span_of(cur()), {std::string(text_of(cur()))});
                continue; // nothing matches now, so this joins what is left and returns
            }
            const Token first = cur();
            at_ += op == Tok::ShiftRight ? 2 : 1;
            foreign_operator(op, first);
            if (op == Tok::DotDot && at(Tok::RightBracket) && open_range_) {
                value = node(NodeKind::Range, start, {value, kNoNode});
                continue;
            }
            waiting_.push_back({value, start, op, level});
            start = cur().start;
            value = unary();
        }
    }

    // "not a == b" is (not a) == b here and not (a == b) in Python, so neither is allowed without ( ).
    void not_before_comparison(NodeIdx left) {
        const std::uint32_t start = ast_.span(left).start, end = end_of_last();
        while (ast_.kind(left) == NodeKind::Binary || ast_.kind(left) == NodeKind::Range || ast_.kind(left) == NodeKind::Unary) {
            if (ast_.kind(left) == NodeKind::Unary && ast_.op(left) == Tok::KwNot) break;
            left = ast_.child(left, 0);
        }
        if (ast_.kind(left) != NodeKind::Unary || text_[ast_.span(left).start] == '!') return; // "!" has its own message
        const std::uint32_t inner = ast_.span(ast_.child(left, 0)).start;
        if (Diagnostic* d = mistake(msg("E0128"), {file_, start, end}))
            d->fix({file_, inner, inner}, "(").fix({file_, end, end}, ")");
    }

    // "&&" and "||" from other languages. The first half was just read.
    void foreign_operator(Tok op, const Token& first) {
        if (op != Tok::Amp && op != Tok::Pipe) return;
        if (!at(op) || cur().space_before) return;
        const Span both{file_, first.start, cur().end};
        const std::string word = op == Tok::Amp ? "and" : "or";
        if (Diagnostic* d = mistake(msg("E0123"), both, {op == Tok::Amp ? "&&" : "||", word}))
            d->fix(both, first.space_before ? word : " " + word + " ");
        ++at_;
        quiet_ = true;
    }

    NodeIdx unary() {
        const Token t = cur();
        if (panic_) return error_node();
        if (t.kind == Tok::Bang) {
            if (Diagnostic* d = mistake(msg("E0123"), span_of(t), {"!", "not"})) d->fix(span_of(t), "not ");
            ++at_;
            return unary_operand(t, Tok::KwNot);
        }
        if (!is_unary(t.kind)) return postfix();
        ++at_;
        return unary_operand(t, t.kind);
    }

    NodeIdx unary_operand(const Token& t, Tok op) {
        const Nested nested(*this);
        if (!nested) return error_node();
        const NodeIdx value = unary();
        return node(NodeKind::Unary, t.start, {value}, static_cast<std::uint32_t>(op));
    }

    NodeIdx postfix() {
        const std::uint32_t start = cur().start;
        NodeIdx value = primary();
        for (;;) {
            if (panic_) return value;
            const Token& t = cur();
            if (t.kind == Tok::Dot) {
                ++at_;
                const NodeIdx n = name();
                value = node(NodeKind::Member, start, {value, n});
                continue;
            }
            if (t.kind == Tok::TypeArgs) {
                const NodeIdx args = type_arguments(true);
                value = node(NodeKind::Generic, start, {value, args});
                continue;
            }
            if (t.space_before) return value;
            const std::size_t mark = scratch_.size();
            if (t.kind == Tok::LeftParen) {
                ++at_;
                scratch_.push_back(value);
                items(Tok::RightParen, [&] { return argument(); });
                need(Tok::RightParen, "`)` or `,`");
                value = finish(NodeKind::Call, start, mark);
            } else if (t.kind == Tok::LeftBracket) {
                ++at_;
                const NodeIdx index = index_value();
                need(Tok::RightBracket, "`]`");
                value = node(NodeKind::Index, start, {value, index});
            } else if (t.kind == Tok::FieldsStart) {
                value = struct_value(start, value);
            } else {
                return value;
            }
        }
    }

    // Expr | [ Expr ] ".." [ Expr ]
    NodeIdx index_value() {
        const std::uint32_t start = cur().start;
        if (!eat(Tok::DotDot)) return expression(true);
        const NodeIdx to = at(Tok::RightBracket) ? kNoNode : expression();
        return node(NodeKind::Range, start, {kNoNode, to});
    }

    NodeIdx struct_value(std::uint32_t start, NodeIdx type_name) {
        ++at_;
        const std::size_t mark = scratch_.size();
        scratch_.push_back(type_name);
        items(Tok::FieldsEnd, [&] {
            const std::uint32_t field = cur().start;
            const NodeIdx n = name();
            need(Tok::Colon, "`:` and a value");
            const NodeIdx value = expression();
            return node(NodeKind::Init, field, {n, value});
        });
        need(Tok::FieldsEnd, "`}` or `,`");
        return finish(NodeKind::StructValue, start, mark);
    }

    NodeIdx argument() {
        if (!panic_ && at(Tok::Ident) && ahead(1).kind == Tok::Equal) {
            const std::uint32_t start = cur().start;
            const NodeIdx n = name();
            ++at_;
            const NodeIdx value = expression();
            return node(NodeKind::NamedArg, start, {n, value});
        }
        return expression();
    }

    NodeIdx primary() {
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        if (panic_) return error_node();
        switch (cur().kind) {
        case Tok::Ident:
            // f"..." of Python
            if ((ahead(1).kind == Tok::String || ahead(1).kind == Tok::StringHead) && ahead(1).start == cur().end && text_of(cur()) == "f") {
                if (Diagnostic* d = mistake(msg("E0101", "f"), span_of(cur()))) d->fix(span_of(cur()), "");
                ++at_;
                return primary();
            }
            return name();
        case Tok::Number: return leaf(NodeKind::Number);
        case Tok::RawString: return leaf(NodeKind::RawText);
        case Tok::KwTrue: case Tok::KwFalse: case Tok::KwNone:
            return leaf(NodeKind::Literal, static_cast<std::uint32_t>(cur().kind));
        case Tok::Error: quiet_ = true; return leaf(NodeKind::Error);
        case Tok::String:
            scratch_.push_back(leaf(NodeKind::TextPart));
            return finish(NodeKind::Text, start, mark);
        case Tok::StringHead: return text_with_values();
        case Tok::LeftParen: {
            ++at_;
            some_items(Tok::RightParen, "a value", [&] { return argument(); });
            const bool comma = before().kind == Tok::Comma;
            need(Tok::RightParen, "`)` or `,`");
            const bool one = scratch_.size() - mark == 1 && !comma;
            return finish(one ? NodeKind::Paren : NodeKind::Tuple, start, mark);
        }
        case Tok::LeftBracket:
            ++at_;
            items(Tok::RightBracket, [&] { return argument(); });
            need(Tok::RightBracket, "`]` or `,`");
            return finish(NodeKind::Array, start, mark);
        case Tok::FieldsStart: return struct_value(start, kNoNode);
        case Tok::KwMatch: return match();
        case Tok::Pipe: {
            ++at_;
            items(Tok::Pipe, [&] {
                const std::uint32_t param = cur().start;
                const NodeIdx n = name(), t = optional_type();
                return node(NodeKind::Param, param, {n, t});
            });
            need(Tok::Pipe, "`|` or `,`");
            const NodeIdx params = finish(NodeKind::Params, start, mark);
            const NodeIdx body = at(Tok::BlockStart) || panic_ ? block() : expression();
            return node(NodeKind::Closure, start, {params, body});
        }
        case Tok::BlockStart:
            if (text_of(cur()) != "{") break;
            fail(msg("E0101", "map"), span_of(cur()));
            return error_node();
        default: break;
        }
        expected("a value");
        return error_node();
    }

    NodeIdx text_with_values() {
        const std::uint32_t start = cur().start;
        const std::size_t mark = scratch_.size();
        do {
            scratch_.push_back(leaf(NodeKind::TextPart));
            scratch_.push_back(expression());
            if (panic_) break;
            if (at(Tok::Colon)) {
                fail(msg("E0124"), span_of(cur()));
                break;
            }
        } while (at(Tok::StringMiddle));
        if (!panic_ && at(Tok::StringTail)) scratch_.push_back(leaf(NodeKind::TextPart));
        else expected("`}`");
        return finish(NodeKind::Text, start, mark);
    }

    const SourceFile& source_;
    std::string_view text_;
    FileId file_;
    const std::vector<Token>& tokens_;
    DiagnosticEngine& diag_;
    Ast ast_;

    std::size_t at_ = 0;
    struct Waiting {
        NodeIdx left;
        std::uint32_t start;
        Tok op;
        int level;
    };
    std::vector<Waiting> waiting_; // operators that wait for the value on their right
    std::vector<NodeIdx> scratch_; // children that wait for their parent
    std::vector<std::uint16_t> heights_; // of every node
    std::uint32_t depth_ = 0;
    bool panic_ = false; // an error was found; nothing matches until recover()
    bool quiet_ = false; // the lexer reported something in this statement, so more messages would only confuse
    bool open_range_ = false; // directly inside [ ], where "a.." may leave out its end
    bool too_deep_reported_ = false;
    bool statement_outside_reported_ = false;
};

} // namespace

Ast parse(const SourceManager& sources, FileId file, const TokenList& tokens, DiagnosticEngine& diag) {
    return Parser(sources, file, tokens, diag).run();
}

} // namespace gijk
