#include "hir/hir.hpp"

#include "sema/literals.hpp"

#include <bit>
#include <functional>
#include <utility>

namespace gijk::hir {
namespace {

class Lowerer {
public:
    Lowerer(Program& program, const SourceManager& sources, const Interner& names)
        : program_(program), types_(program.types), sources_(sources), names_(names), quiet_(sources) {}

    Function run(std::uint32_t index) {
        const FnDecl& f = program_.functions[index];
        fn_ = &f;
        out_ = {};
        out_.decl = index;
        module_ = f.module;
        for (const Local& l : f.locals) {
            LocalVar v;
            v.name = names_.text(l.name);
            v.type = l.type;
            v.at = l.at;
            v.set_once = l.starts_empty && !l.changes;
            v.changes = l.changes;
            v.is_param = l.is_param;
            v.is_inout = kind(l.type) == TypeKind::Inout;
            out_.locals.push_back(v);
        }
        const Span end = end_of(at(f.node));
        out_.body = block([&] {
            for (std::uint32_t i = 0; i < f.params.size(); ++i) scopes_.back().drops.push_back(i);
            const NodeIdx body = ast().child(f.node, 2);
            for (const NodeIdx s : ast().children(body)) statement(s);
            if (f.error != type::None && f.result == type::Void) leave_function(kNone, end);
        }, end);
        return std::move(out_);
    }

private:
    struct Scope {
        enum class Kind : std::uint8_t { Block, Statement, Loop } kind;
        std::vector<std::uint32_t> drops{}; // locals that end with it
    };

    // ---- Short names ----

    const Ast& ast() const { return program_.modules[module_].ast; }
    const NodeInfo& info(NodeIdx n) const { return program_.modules[module_].info[n]; }
    Span at(NodeIdx n) const { return ast().span(n); }
    static Span end_of(Span s) { return {s.file, s.end == 0 ? 0 : s.end - 1, s.end}; }
    std::string_view source(NodeIdx n) const {
        const Span s = at(n);
        return sources_.file(s.file).text().substr(s.start, s.end - s.start);
    }
    NodeIdx peel(NodeIdx n) const {
        while (ast().kind(n) == NodeKind::Paren) n = ast().child(n, 0);
        return n;
    }
    TypeKind kind(TypeId t) const { return types_.kind(t); }
    bool is_ref(TypeId t) const { return kind(t) == TypeKind::View || kind(t) == TypeKind::Inout; }
    TypeId base(TypeId t) const { return is_ref(t) ? types_.arg(t) : t; }
    // The default values of a generic struct are written with its type parameters.
    TypeId fill(TypeId t) { return with_.empty() ? t : types_.substitute(t, params_, with_); }
    TypeId type_of(NodeIdx n) { return fill(info(n).type); }
    TypeId want_of(NodeIdx n) {
        const TypeId w = info(n).want;
        return w == type::None ? type_of(n) : fill(w);
    }
    bool needs_drop(TypeId t) { return !program_.is_copy(t); }
    // ---- Building ----

    ExprIdx add(Expr e) {
        out_.exprs.push_back(e);
        return static_cast<ExprIdx>(out_.exprs.size() - 1);
    }
    ExprIdx make(Op op, TypeId t, Span s, ExprIdx a = 0, ExprIdx b = 0, std::uint32_t index = 0) {
        Expr e;
        e.op = op;
        e.type = t;
        e.a = a;
        e.b = b;
        e.index = index;
        e.span = s;
        return add(e);
    }
    ExprIdx make_with(Op op, TypeId t, Span s, const std::vector<ExprIdx>& args, std::uint32_t index = 0, ExprIdx a = 0) {
        Expr e;
        e.op = op;
        e.type = t;
        e.a = a;
        e.index = index;
        e.span = s;
        e.first = static_cast<std::uint32_t>(out_.args.size());
        e.count = static_cast<std::uint32_t>(args.size());
        out_.args.insert(out_.args.end(), args.begin(), args.end());
        return add(e);
    }
    ExprIdx usize(std::uint64_t n, Span s) {
        const ExprIdx e = make(Op::Int, type::Usize, s);
        out_.exprs[e].number = n;
        return e;
    }
    ExprIdx text(std::string value, TypeId t, Span s) {
        out_.texts.push_back(std::move(value));
        return make(Op::Text, t, s, 0, 0, static_cast<std::uint32_t>(out_.texts.size() - 1));
    }
    const Expr& expr(ExprIdx e) const { return out_.exprs[e]; }

    void emit(Stmt s) {
        out_.stmts.push_back(s);
        list_->push_back(static_cast<StmtIdx>(out_.stmts.size() - 1));
    }
    void init(std::uint32_t local, ExprIdx value, Span s) { emit({StmtKind::Init, DropKind::Unknown, local, value, 0, 0, 0, 0, s}); }
    void declare(std::uint32_t local, Span s) { emit({StmtKind::Declare, DropKind::Unknown, local, 0, 0, 0, 0, 0, s}); }
    void assign(ExprIdx place, ExprIdx value, Span s, DropKind drop = DropKind::Unknown) {
        emit({StmtKind::Assign, drop, 0, place, value, 0, 0, 0, s});
    }
    void eval(ExprIdx value, Span s) { emit({StmtKind::Eval, DropKind::Unknown, 0, value, 0, 0, 0, 0, s}); }
    void branch(ExprIdx test, BlockIdx yes, BlockIdx no, Span s) { emit({StmtKind::If, DropKind::Unknown, 0, test, 0, yes, no, 0, s}); }
    void drop(std::uint32_t local, Span s) { emit({StmtKind::Drop, DropKind::Unknown, local, 0, 0, 0, 0, 0, s}); }

    template <class F> BlockIdx raw_block(F&& fill_it) {
        std::vector<StmtIdx> fresh;
        std::vector<StmtIdx>* const outer = std::exchange(list_, &fresh);
        fill_it();
        list_ = outer;
        out_.blocks.push_back(std::move(fresh));
        return static_cast<BlockIdx>(out_.blocks.size() - 1);
    }

    // A block with its own variables. They end with it, the last one first.
    template <class F> BlockIdx block(F&& fill_it, Span end, Scope::Kind kind = Scope::Kind::Block) {
        return raw_block([&] {
            scopes_.push_back({kind});
            fill_it();
            close(end);
        });
    }
    void close(Span s) {
        const Scope done = std::move(scopes_.back());
        scopes_.pop_back();
        drops(done, s);
    }
    void drops(const Scope& scope, Span s) {
        for (std::size_t i = scope.drops.size(); i-- > 0;)
            if (needs_drop(out_.locals[scope.drops[i]].type)) drop(scope.drops[i], s);
    }

    std::uint32_t hidden(const char* name, TypeId t, Span s, bool tracked) {
        LocalVar v;
        v.name = name;
        v.type = t;
        v.at = s;
        v.hidden = true;
        v.tracked = tracked;
        v.changes = true;
        out_.locals.push_back(v);
        return static_cast<std::uint32_t>(out_.locals.size() - 1);
    }
    // A value that ends with the statement around it. After `let`, a value that something still looks at stays.
    std::uint32_t temporary(const char* name, TypeId t, Span s) {
        const std::uint32_t l = hidden(name, t, s, true);
        std::size_t i = scopes_.size() - 1;
        while (keep_ && i > 0 && scopes_[i].kind == Scope::Kind::Statement) --i;
        scopes_[i].drops.push_back(l);
        return l;
    }
    ExprIdx local(std::uint32_t l, Span s) { return make(Op::Local, out_.locals[l].type, s, 0, 0, l); }
    ExprIdx read(ExprIdx place, Span s) {
        const TypeId t = expr(place).type;
        return make(program_.is_copy(t) ? Op::Copy : Op::Move, t, s, place);
    }
    ExprIdx store(const char* name, ExprIdx value, Span s) { // gives the place
        const std::uint32_t l = temporary(name, expr(value).type, s);
        init(l, value, s);
        return local(l, s);
    }
    ExprIdx follow(ExprIdx place, Span s) { // through view and inout
        const TypeId t = expr(place).type;
        return is_ref(t) ? make(Op::Deref, types_.arg(t), s, make(Op::Copy, t, s, place)) : place;
    }
    ExprIdx negate(ExprIdx e, Span s) { return make(Op::Not, type::Bool, s, e); }

    // ---- Order ----

    // Code that needs no statement of its own and changes nothing.
    bool simple(NodeIdx n) const {
        switch (ast().kind(n)) {
        case NodeKind::Name: case NodeKind::Number: case NodeKind::Literal: case NodeKind::RawText: return true;
        case NodeKind::Text: return ast().children(n).size() == 1;
        case NodeKind::Paren: case NodeKind::Range: case NodeKind::Binary: case NodeKind::Index: break;
        case NodeKind::Member: return simple(ast().child(n, 0));
        case NodeKind::Unary:
            if (ast().op(n) == Tok::KwTry) return false;
            break;
        case NodeKind::Call: {
            const NodeInfo& i = info(n);
            if (i.ref != RefKind::Builtin || static_cast<Builtin>(i.index) != Builtin::Convert) return false;
            return simple(ast().child(n, 1));
        }
        case NodeKind::None: return true;
        default: return false;
        }
        for (const NodeIdx c : ast().children(n))
            if (!simple(c)) return false;
        return true;
    }
    // Simple code that may stop the program.
    bool may_stop(NodeIdx n) const {
        switch (ast().kind(n)) {
        case NodeKind::Index: case NodeKind::Call: return true;
        case NodeKind::Binary: if (!is_comparison(ast().op(n)) && ast().op(n) != Tok::KwAnd && ast().op(n) != Tok::KwOr) return true; break;
        case NodeKind::Unary: if (ast().op(n) == Tok::Minus && ast().kind(ast().child(n, 0)) != NodeKind::Number) return true; break;
        default: break;
        }
        for (const NodeIdx c : ast().children(n))
            if (may_stop(c)) return true;
        return false;
    }
    // Gives the same value whatever other code does.
    bool constant_code(NodeIdx n) const {
        n = peel(n);
        switch (ast().kind(n)) {
        case NodeKind::Number: case NodeKind::Literal: case NodeKind::RawText: return true;
        case NodeKind::Text: return ast().children(n).size() == 1;
        case NodeKind::Name: {
            if (info(n).ref == RefKind::Const) return true;
            const LocalVar& l = out_.locals[info(n).index];
            return info(n).ref == RefKind::Local && !l.changes && !is_ref(l.type);
        }
        default: return false;
        }
    }
    static bool is_comparison(Tok op) {
        return op == Tok::EqualEqual || op == Tok::BangEqual || op == Tok::Less || op == Tok::LessEqual ||
               op == Tok::Greater || op == Tok::GreaterEqual;
    }

    // Makes sure that code which runs later cannot change what an expression gives.
    ExprIdx settle(ExprIdx e) {
        const Expr x = expr(e);
        switch (x.op) {
        case Op::Unit: case Op::Int: case Op::Float: case Op::Bool: case Op::Text: case Op::Empty: return e;
        case Op::View: case Op::Inout: case Op::AsStr: case Op::AsSlice: {
            const ExprIdx a = settle_place(x.a); // may move the list of expressions
            out_.exprs[e].a = a;
            return e;
        }
        case Op::Copy:
            if (expr(x.a).op == Op::Local && !out_.locals[expr(x.a).index].changes) return e;
            break;
        case Op::Move:
            if (expr(x.a).op == Op::Local && out_.locals[expr(x.a).index].tracked) return e;
            break;
        default: break;
        }
        if (x.type == type::Void || x.type == type::Never) {
            eval(e, x.span);
            return make(Op::Unit, x.type, x.span);
        }
        return read(store("value", e, x.span), x.span);
    }
    ExprIdx settle_place(ExprIdx p) {
        const Expr x = expr(p);
        if (x.op == Op::Local || x.op == Op::None) return p;
        if (x.op == Op::Deref) {
            const ExprIdx a = settle(x.a);
            out_.exprs[p].a = a;
            return p;
        }
        const ExprIdx a = settle_place(x.a);
        const ExprIdx b = x.op == Op::Index ? settle(x.b) : x.b;
        out_.exprs[p].a = a;
        out_.exprs[p].b = b;
        return p;
    }

    using Step = std::pair<NodeIdx, std::function<ExprIdx()>>;
    // Runs the steps from left to right. C does not promise an order for the parts of an expression, so a part that
    // matters for later ones gets a statement of its own.
    std::vector<ExprIdx> in_order(const std::vector<Step>& steps) {
        std::vector<ExprIdx> done;
        for (std::size_t i = 0; i < steps.size(); ++i) {
            bool effect = false, stops = false, reads = false;
            for (std::size_t j = i + 1; j < steps.size(); ++j) {
                effect = effect || !simple(steps[j].first);
                stops = stops || may_stop(steps[j].first);
                reads = reads || !constant_code(steps[j].first);
            }
            ExprIdx e = steps[i].second();
            const NodeIdx n = steps[i].first;
            if (effect || (stops && may_stop(n)) || ((stops || reads) && !simple(n))) e = settle(e);
            done.push_back(e);
        }
        return done;
    }
    Step step(NodeIdx n) {
        return {n, [this, n] { return value(n); }};
    }

    // ---- Places ----

    // Where a value is, seen through view and inout. A new value gets a hidden variable.
    ExprIdx place(NodeIdx n) {
        n = peel(n);
        const Span s = at(n);
        switch (ast().kind(n)) {
        case NodeKind::Name: {
            if (info(n).ref != RefKind::Local) break;
            ExprIdx p = local(info(n).index, s);
            if (info(n).narrowed) p = make(Op::SomeValue, types_.arg(expr(p).type), s, p);
            return follow(p, s);
        }
        case NodeKind::Member: {
            if (info(n).ref != RefKind::Field) break;
            const ExprIdx b = place(ast().child(n, 0));
            return follow(make(Op::Field, type_of(n), s, b, 0, info(n).index), s);
        }
        case NodeKind::Index: {
            const NodeIdx i = ast().child(n, 1);
            if (ast().kind(i) == NodeKind::Range) break;
            const NodeIdx b = ast().child(n, 0);
            ExprIdx owner = place(b);
            if (!simple(i)) owner = settle_place(owner);
            return follow(make(Op::Index, type_of(n), s, owner, value(i)), s);
        }
        default: break;
        }
        const ExprIdx v = raw(n);
        const TypeId t = expr(v).type;
        if (is_ref(t)) return make(Op::Deref, types_.arg(t), s, v);
        return store("value", v, s);
    }

    // ---- Values ----

    // The value of a node, as the type that its context needs.
    ExprIdx value(NodeIdx n) { return as(n, type_of(n), want_of(n)); }

    ExprIdx as(NodeIdx n, TypeId have, TypeId want) {
        const Span s = at(n);
        if (have == want || have == type::Never) return raw(n);
        const TypeKind w = kind(want);
        if (w == TypeKind::Optional && kind(have) != TypeKind::Optional) return make(Op::Some, want, s, as(n, have, types_.arg(want)));
        const TypeId b = base(have);
        if (want == type::Str && b == type::String) return make(Op::AsStr, want, s, place(n));
        if (w == TypeKind::View || w == TypeKind::Inout) {
            const TypeId to = types_.arg(want);
            if (kind(to) == TypeKind::Slice && kind(b) != TypeKind::Slice) return make(Op::AsSlice, want, s, place(n));
            if (kind(to) == TypeKind::Slice) return retype(raw(n), want);
            return make(w == TypeKind::View ? Op::View : Op::Inout, want, s, place(n));
        }
        if (is_ref(have)) return read(place(n), s);
        return raw(n);
    }
    ExprIdx retype(ExprIdx e, TypeId t) {
        out_.exprs[e].type = t;
        return e;
    }
    // The same for a value that is already there.
    ExprIdx convert(ExprIdx e, TypeId want) {
        const TypeId have = expr(e).type;
        const Span s = expr(e).span;
        if (have == want) return e;
        if (kind(want) == TypeKind::Optional && kind(have) != TypeKind::Optional) return make(Op::Some, want, s, convert(e, types_.arg(want)));
        if (!is_ref(have)) return e;
        const ExprIdx p = make(Op::Deref, types_.arg(have), s, e);
        return want == type::Str && types_.arg(have) == type::String ? make(Op::AsStr, want, s, p) : read(p, s);
    }

    ExprIdx constant(const ConstValue& v, TypeId t, Span s) {
        switch (v.kind) {
        case ConstValue::Kind::Int: {
            if (is_float(t)) return real(static_cast<double>(v.magnitude) * (v.negative ? -1 : 1), t, s);
            const ExprIdx e = make(Op::Int, t, s, 0, 0, v.negative ? 1 : 0);
            out_.exprs[e].number = v.magnitude;
            return e;
        }
        case ConstValue::Kind::Float: return real(v.number, t, s);
        case ConstValue::Kind::Bool: return make(Op::Bool, t, s, 0, 0, v.truth ? 1 : 0);
        case ConstValue::Kind::Text: return text(v.text, t, s);
        default: return make(Op::Unit, t, s);
        }
    }
    ExprIdx real(double d, TypeId t, Span s) {
        const ExprIdx e = make(Op::Float, t, s);
        out_.exprs[e].number = std::bit_cast<std::uint64_t>(d);
        return e;
    }
    std::string part_text(NodeIdx n) { return text_value(source(n), ast().kind(n) == NodeKind::RawText, at(n), quiet_); }

    // The value of a node as the type it has by itself.
    ExprIdx raw(NodeIdx n) {
        const Span s = at(n);
        const ExprIdx region = std::exchange(region_, kNone);
        switch (ast().kind(n)) {
        case NodeKind::Paren: region_ = region; return value(ast().child(n, 0));
        case NodeKind::Number: return constant(number_value(source(n), s, quiet_), type_of(n), s);
        case NodeKind::Literal:
            if (ast().op(n) == Tok::KwNone) return make(Op::Empty, type_of(n), s);
            return make(Op::Bool, type::Bool, s, 0, 0, ast().op(n) == Tok::KwTrue ? 1 : 0);
        case NodeKind::RawText: return text(part_text(n), type_of(n), s);
        case NodeKind::Text:
            if (ast().children(n).size() == 1) return text(part_text(ast().child(n, 0)), type_of(n), s);
            return interpolated(n, region);
        case NodeKind::Name:
            if (info(n).ref == RefKind::Const) {
                const ConstDecl& c = program_.consts[info(n).index];
                return constant(c.value, c.type, s);
            } else {
                ExprIdx p = local(info(n).index, s);
                if (info(n).narrowed) p = make(Op::SomeValue, types_.arg(expr(p).type), s, p);
                return read(p, s);
            }
        case NodeKind::Member: return member(n);
        case NodeKind::Index:
            if (ast().kind(ast().child(n, 1)) == NodeKind::Range) return cut(n);
            return read(place(n), s);
        case NodeKind::Tuple: {
            std::vector<Step> steps;
            for (const NodeIdx c : ast().children(n)) steps.push_back(step(c));
            return make_with(Op::Tuple, type_of(n), s, in_order(steps));
        }
        case NodeKind::Array: {
            std::vector<Step> steps;
            for (const NodeIdx c : ast().children(n)) steps.push_back(step(c));
            const bool list = kind(type_of(n)) == TypeKind::List;
            return make_with(list ? Op::List : Op::Array, type_of(n), s, in_order(steps), 0, region);
        }
        case NodeKind::Unary: return unary(n);
        case NodeKind::Binary: return binary(n);
        case NodeKind::StructValue: return struct_value(n);
        case NodeKind::Call: return call(n, region);
        case NodeKind::Using: {
            const NodeIdx r = ast().child(n, 1);
            const ExprIdx p = make(Op::Inout, types_.make(TypeKind::Inout, {type::Region}), at(r), settle_place(place(r)));
            region_ = p;
            return value(ast().child(n, 0));
        }
        case NodeKind::Coalesce: return coalesce(n);
        case NodeKind::Catch: return catch_error(n);
        case NodeKind::Match: return match(n, false);
        default: return make(Op::Unit, type::Void, s);
        }
    }

    ExprIdx member(NodeIdx n) {
        const Span s = at(n);
        const NodeInfo& i = info(n);
        if (i.ref == RefKind::Case) return make_with(Op::Case, type_of(n), s, {}, i.index);
        if (i.ref == RefKind::Const) {
            const ConstDecl& c = program_.consts[i.index];
            return constant(c.value, c.type, s);
        }
        if (i.ref == RefKind::Builtin) {
            const NodeIdx b = ast().child(n, 0);
            const bool str = base(type_of(b)) == type::Str;
            const ExprIdx owner = str ? convert_text(b) : make(Op::View, types_.view(base(type_of(b))), s, place(b));
            return make_with(Op::Builtin, type::Usize, s, {owner}, i.index);
        }
        return read(place_or_part(n), s);
    }
    ExprIdx convert_text(NodeIdx n) { return as(n, type_of(n), type::Str); }

    // `f().x`: a plain part is copied out of the hidden value.
    ExprIdx place_or_part(NodeIdx n) {
        const ExprIdx b = place(ast().child(n, 0));
        return make(Op::Field, type_of(n), at(n), b, 0, info(n).index);
    }

    ExprIdx cut(NodeIdx n) {
        const Span s = at(n);
        const NodeIdx b = ast().child(n, 0), r = ast().child(n, 1);
        const NodeIdx from = ast().child(r, 0), to = ast().child(r, 1);
        const TypeId t = type_of(n);
        std::vector<Step> steps;
        steps.emplace_back(b, [&, this] {
            if (t == type::Str) return convert_text(b);
            const TypeId owner = base(type_of(b));
            if (kind(owner) == TypeKind::Slice) return retype(raw(b), t);
            return make(Op::AsSlice, t, at(b), place(b));
        });
        if (from != kNoNode) steps.push_back(step(from));
        if (to != kNoNode) steps.push_back(step(to));
        const std::vector<ExprIdx> done = in_order(steps);
        std::size_t next = 1;
        const ExprIdx start = from == kNoNode ? ExprIdx{kNone} : done[next++];
        const ExprIdx stop = to == kNoNode ? ExprIdx{kNone} : done[next];
        const ExprIdx e = make(Op::Cut, t, s, done[0], start);
        out_.exprs[e].c = stop;
        return e;
    }

    ExprIdx unary(NodeIdx n) {
        const Span s = at(n);
        const NodeIdx c = ast().child(n, 0);
        const TypeId t = type_of(n);
        switch (ast().op(n)) {
        case Tok::Minus:
            if (ast().kind(c) == NodeKind::Number) {
                ConstValue v = number_value(source(c), at(c), quiet_);
                if (v.kind == ConstValue::Kind::Int && !is_float(t)) return constant(whole(v.magnitude, true), t, s);
                return real(-(v.kind == ConstValue::Kind::Int ? static_cast<double>(v.magnitude) : v.number), t, s);
            }
            return make(Op::Neg, t, s, value(c));
        case Tok::Tilde: return make(Op::BitNot, t, s, value(c));
        case Tok::KwNot: return negate(value(c), s);
        case Tok::KwView:
        case Tok::KwInout:
            if (is_ref(t) && kind(types_.arg(t)) == TypeKind::Slice) { // a part of a list, or a slice
                const NodeIdx p = peel(c);
                return retype(ast().kind(p) == NodeKind::Index ? cut(p) : raw(p), t);
            }
            if (!is_ref(t)) return as(c, type_of(c), t);
            return make(ast().op(n) == Tok::KwView ? Op::View : Op::Inout, t, s, place(c));
        default: { // try
            const TypeId result = type_of(c);
            if (kind(result) != TypeKind::Result) return raw(c);
            const std::uint32_t r = hidden("result", result, s, false);
            init(r, raw(c), s);
            branch(negate(make(Op::IsOk, type::Bool, s, local(r, s)), s), raw_block([&] {
                ExprIdx e = move(make(Op::ErrValue, types_.arg(result, 1), s, local(r, s)), s);
                if (info(n).index == 1) e = general_error(e, s);
                leave_function(make(Op::Err, returned(), s, e), s);
            }), kNone, s);
            return good_value(r, result, s);
        }
        }
    }
    // The text of an error becomes the message of an `Error`, and the old error ends.
    ExprIdx general_error(ExprIdx e, Span s) {
        const TypeId t = expr(e).type;
        const std::uint32_t old = hidden("error", t, s, true), message = hidden("message", type::String, s, true);
        init(old, e, s);
        init(message, make_with(Op::Builtin, type::String, s, {}, static_cast<std::uint32_t>(Builtin::New)), s);
        const ExprIdx seen = types_.view(t) == t ? read(local(old, s), s) : make(Op::View, types_.view(t), s, local(old, s));
        show(make(Op::Inout, types_.make(TypeKind::Inout, {type::String}), s, local(message, s)), seen, s);
        if (needs_drop(t)) drop(old, s);
        return make_with(Op::Struct, fn_->error, s, {move(local(message, s), s)});
    }
    ExprIdx move(ExprIdx p, Span s) { return read(p, s); }
    ExprIdx good_value(std::uint32_t r, TypeId result, Span s) {
        const TypeId t = types_.arg(result, 0);
        if (t == type::Void) return make(Op::Unit, t, s);
        return move(make(Op::OkValue, t, s, local(r, s)), s);
    }
    TypeId returned() { // what the C function gives back
        return fn_->error == type::None ? fn_->result : types_.make(TypeKind::Result, {fn_->result, fn_->error});
    }

    // Code that runs only sometimes. It may stand inside an expression when it needs no statement.
    struct Later {
        ExprIdx value;
        std::vector<StmtIdx> statements;
        Scope scope;
    };
    Later value_later(NodeIdx n) {
        Later out{kNone, {}, {Scope::Kind::Block}};
        const bool outer_keep = std::exchange(keep_, false);
        std::vector<StmtIdx>* const outer = std::exchange(list_, &out.statements);
        scopes_.push_back({Scope::Kind::Block});
        out.value = value(n);
        out.scope = std::move(scopes_.back());
        scopes_.pop_back();
        list_ = outer;
        keep_ = outer_keep;
        return out;
    }
    BlockIdx finish_later(const Later& later, ExprIdx target, Span s) {
        const BlockIdx b = raw_block([&] {
            assign(target, later.value, s);
            drops(later.scope, s);
        });
        out_.blocks[b].insert(out_.blocks[b].begin(), later.statements.begin(), later.statements.end());
        return b;
    }

    ExprIdx binary(NodeIdx n) {
        const Span s = at(n);
        const NodeIdx l = ast().child(n, 0), r = ast().child(n, 1);
        const Tok op = ast().op(n);
        if (op == Tok::KwAnd || op == Tok::KwOr) {
            const ExprIdx a = value(l);
            const Later later = value_later(r);
            if (later.statements.empty()) return make(op == Tok::KwAnd ? Op::And : Op::Or, type::Bool, s, a, later.value);
            const std::uint32_t t = temporary("both", type::Bool, s);
            init(t, a, s);
            const ExprIdx known = make(Op::Copy, type::Bool, s, local(t, s));
            const BlockIdx more = finish_later(later, local(t, s), at(r));
            branch(op == Tok::KwAnd ? known : negate(known, s), more, kNone, s);
            return make(Op::Copy, type::Bool, s, local(t, s));
        }
        const auto none = [&](NodeIdx x) { return ast().kind(peel(x)) == NodeKind::Literal && ast().op(peel(x)) == Tok::KwNone; };
        if (none(l) || none(r)) {
            const ExprIdx some = make(Op::IsSome, type::Bool, s, place(none(l) ? r : l));
            return op == Tok::EqualEqual ? negate(some, s) : some;
        }
        const std::vector<ExprIdx> sides = in_order({step(l), step(r)});
        const bool texts = is_comparison(op) && expr(sides[0]).type == type::Str;
        const ExprIdx e = make(texts ? Op::TextCompare : Op::Binary, type_of(n), s, sides[0], sides[1]);
        out_.exprs[e].tok = op;
        return e;
    }

    ExprIdx struct_value(NodeIdx n) {
        const Span s = at(n);
        const TypeId t = type_of(n);
        const StructDecl& d = program_.structs[types_.data(t)];
        const auto inits = ast().children(n).subspan(1);
        std::vector<Step> steps;
        for (const NodeIdx i : inits) steps.push_back(step(ast().child(i, 1)));
        const std::vector<ExprIdx> done = in_order(steps);
        std::vector<ExprIdx> fields(d.fields.size(), kNone);
        for (std::size_t i = 0; i < inits.size(); ++i) fields[info(inits[i]).index] = done[i];
        for (std::size_t i = 0; i < fields.size(); ++i) {
            if (fields[i] != kNone) continue;
            // The default is written in the file of the struct.
            const std::uint32_t outer = std::exchange(module_, d.module);
            const std::vector<TypeId> params = std::exchange(params_, d.params);
            const std::vector<TypeId> with = std::exchange(with_, {types_.args(t).begin(), types_.args(t).end()});
            fields[i] = value(d.fields[i].value);
            module_ = outer;
            params_ = params;
            with_ = with;
        }
        return make_with(Op::Struct, t, s, fields);
    }

    ExprIdx call(NodeIdx n, ExprIdx region) {
        const Span s = at(n);
        const NodeInfo i = info(n);
        const auto args = ast().children(n).subspan(1);
        if (i.ref == RefKind::Builtin) return builtin(n, static_cast<Builtin>(i.index), region);
        std::vector<Step> steps;
        std::vector<std::size_t> target;
        std::size_t next = 0;
        if (i.ref == RefKind::Function && program_.functions[i.index].has_self) {
            NodeIdx c = ast().child(n, 0);
            if (ast().kind(c) == NodeKind::Generic) c = ast().child(c, 0);
            steps.push_back(step(ast().child(c, 0)));
            target.push_back(next++);
        }
        for (const NodeIdx a : args) {
            const bool named = ast().kind(a) == NodeKind::NamedArg;
            steps.push_back(step(named ? ast().child(a, 1) : a));
            target.push_back(named ? info(a).index : next);
            ++next;
        }
        const std::vector<ExprIdx> done = in_order(steps);
        std::vector<ExprIdx> ordered(done.size());
        for (std::size_t k = 0; k < done.size(); ++k) ordered[target[k]] = done[k];
        if (i.ref == RefKind::Case) return make_with(Op::Case, type_of(n), s, ordered, i.index);
        if (const auto check = program_.functions[i.index].check) return make_with(Op::Builtin, type_of(n), s, ordered, static_cast<std::uint32_t>(*check));
        const ExprIdx e = make_with(Op::Call, type_of(n), s, ordered, i.index);
        out_.exprs[e].type_args = with_.empty() ? i.type_args : filled_list(i.type_args);
        return e;
    }
    std::uint32_t filled_list(std::uint32_t index) {
        std::vector<TypeId> items = program_.type_lists[index];
        for (TypeId& t : items) t = fill(t);
        program_.type_lists.push_back(std::move(items));
        return static_cast<std::uint32_t>(program_.type_lists.size() - 1);
    }

    // ---- Text ----

    // How a value is handed to Show: small values as they are, others by view.
    ExprIdx shown(NodeIdx n) {
        const TypeId t = type_of(n), b = base(t);
        if (b == type::String || b == type::Str) return convert_text(n);
        if (types_.view(b) == b) return as(n, t, b);
        return make(Op::View, types_.view(b), at(n), place(n));
    }
    void show(ExprIdx to, ExprIdx what, Span s) { eval(make(Op::Show, type::Void, s, to, what), s); }

    // Writes the parts of a text one after the other. All values are ready before the first one is written.
    void show_parts(NodeIdx n, const std::function<ExprIdx()>& to, const std::string& end) {
        std::vector<std::string> plain;
        std::vector<Step> steps;
        n = peel(n);
        if (ast().kind(n) == NodeKind::Text) {
            const auto parts = ast().children(n);
            for (std::size_t i = 0; i < parts.size(); ++i) {
                if (i % 2 == 0) plain.push_back(part_text(parts[i]));
                else steps.emplace_back(parts[i], [this, p = parts[i]] { return shown(p); });
            }
        } else {
            plain = {"", ""};
            steps.emplace_back(n, [this, n] { return shown(n); });
        }
        plain.back() += end;
        std::vector<ExprIdx> values = in_order(steps);
        for (std::size_t i = plain[0].empty() ? 1 : 0; i < values.size(); ++i)
            if (!simple(steps[i].first) || may_stop(steps[i].first)) values[i] = settle(values[i]);
        for (std::size_t i = 0; i < plain.size(); ++i) {
            if (!plain[i].empty()) show(to(), text(plain[i], type::Str, at(n)), at(n));
            if (i < values.size()) show(to(), values[i], at(steps[i].first));
        }
    }
    ExprIdx interpolated(NodeIdx n, ExprIdx region) { return interpolated(n, region, at(n)); }
    ExprIdx interpolated(NodeIdx n, ExprIdx region, Span s) { // s: with format( ) around it
        const std::uint32_t t = temporary("text", type::String, s);
        init(t, make_with(Op::Builtin, type::String, s, {}, static_cast<std::uint32_t>(Builtin::New), region), s);
        const TypeId ref = types_.make(TypeKind::Inout, {type::String});
        show_parts(n, [&] { return make(Op::Inout, ref, s, local(t, s)); }, "");
        return make(Op::Move, type::String, s, local(t, s));
    }

    ExprIdx builtin(NodeIdx n, Builtin b, ExprIdx region) {
        const Span s = at(n);
        const auto args = ast().children(n).subspan(1);
        const TypeId t = type_of(n);
        switch (b) {
        case Builtin::Print:
            show_parts(args[0], [] { return ExprIdx{kNone}; }, "\n");
            return make(Op::Unit, type::Void, s);
        case Builtin::Format: return interpolated(args[0], region, s);
        case Builtin::Convert: return make(Op::Convert, t, s, value(args[0]));
        default: break;
        }
        const auto index = static_cast<std::uint32_t>(b);
        std::vector<Step> steps;
        NodeIdx c = ast().child(n, 0);
        if (ast().kind(c) == NodeKind::Generic) c = ast().child(c, 0); // text.parse<i64>()
        const bool on_type = b == Builtin::New || b == Builtin::WithCapacity || is_std_function(b) ||
                             b == Builtin::RawOf || b == Builtin::RawNull;
        if (!on_type) {
            const NodeIdx self = ast().child(c, 0);
            // A plain value is its own copy.
            if (b == Builtin::Copy && types_.view(t) == t) return as(self, type_of(self), t);
            steps.push_back(step(self));
        }
        for (const NodeIdx a : args) steps.push_back(step(a));
        return make_with(Op::Builtin, t, s, in_order(steps), index, region);
    }

    // ---- Values with several ways ----

    ExprIdx coalesce(NodeIdx n) {
        const Span s = at(n);
        const NodeIdx l = ast().child(n, 0), r = ast().child(n, 1);
        const TypeId result = type_of(n), optional = type_of(l);
        if (kind(optional) != TypeKind::Optional) return raw(l);
        const TypeId inner = types_.arg(optional);
        const NodeKind k = ast().kind(r);
        const bool leaves = k == NodeKind::Return || k == NodeKind::Break || k == NodeKind::Continue;
        ExprIdx from;
        if (program_.is_copy(optional)) {
            from = place(l);
        } else {
            const std::uint32_t h = hidden("maybe", optional, s, false);
            init(h, raw(l), s);
            from = local(h, s);
        }
        const auto part = [&] { return make(Op::SomeValue, inner, s, from); };
        if (leaves) {
            from = settle_place(from);
            branch(negate(make(Op::IsSome, type::Bool, s, from), s), raw_block([&] { statement(r); }), kNone, s);
            return read(part(), s);
        }
        if (!simple(r) || may_stop(r) || result != inner || !program_.is_copy(result)) from = settle_place(from);
        const Later later = value_later(r);
        if (later.statements.empty() && result == inner && program_.is_copy(result)) return make(Op::OrElse, result, s, from, later.value);
        const std::uint32_t t = temporary("value", result, s);
        declare(t, s);
        const BlockIdx yes = raw_block([&] {
            assign(local(t, s), result == optional ? read(from, s) : convert(read(part(), s), result), s);
        });
        const BlockIdx no = finish_later(later, local(t, s), at(r));
        branch(make(Op::IsSome, type::Bool, s, from), yes, no, s);
        return read(local(t, s), s);
    }

    ExprIdx catch_error(NodeIdx n) {
        const Span s = at(n);
        const NodeIdx call_node = ast().child(n, 0), bound = ast().child(n, 1), handler = ast().child(n, 2);
        const TypeId result = type_of(call_node);
        const std::uint32_t r = hidden("result", result, s, false);
        init(r, raw(call_node), s);
        const TypeId good = types_.arg(result, 0);
        const bool gives = good != type::Void && ast().kind(handler) != NodeKind::Block;
        const std::uint32_t t = gives ? temporary("value", good, s) : 0;
        if (gives) declare(t, s);
        const BlockIdx failed = block([&] {
            const std::uint32_t e = bound != kNoNode ? info(bound).index : hidden("error", types_.arg(result, 1), s, true);
            init(e, move(make(Op::ErrValue, types_.arg(result, 1), s, local(r, s)), s), s);
            scopes_.back().drops.push_back(e);
            if (ast().kind(handler) == NodeKind::Block) {
                for (const NodeIdx x : ast().children(handler)) statement(x);
            } else if (gives) {
                assign(local(t, s), value(handler), at(handler));
            } else {
                discard(value(handler), at(handler));
            }
        }, end_of(at(handler)));
        const ExprIdx ok = make(Op::IsOk, type::Bool, s, local(r, s));
        if (!gives) {
            branch(negate(ok, s), failed, kNone, s);
            return good_value(r, result, s);
        }
        branch(ok, raw_block([&] { assign(local(t, s), good_value(r, result, s), s); }), failed, s);
        return read(local(t, s), s);
    }

    void discard(ExprIdx e, Span s) {
        const TypeId t = expr(e).type;
        const Op op = expr(e).op;
        if (op == Op::Unit || op == Op::Copy) return;
        if (t != type::Void && needs_drop(t)) store("unused", e, s);
        else eval(e, s);
    }

    ExprIdx match(NodeIdx n, bool statement_only) {
        const Span s = at(n);
        const NodeIdx subject = ast().child(n, 0);
        const auto arms = ast().children(n).subspan(1);
        const TypeId whole = base(type_of(subject));
        const ExprIdx from = settle_place(place(subject));
        const bool optional = kind(whole) == TypeKind::Optional;
        const TypeId result = type_of(n);
        const bool gives = !statement_only && result != type::Void && result != type::Never;
        const std::uint32_t t = gives ? temporary("value", result, s) : 0;
        if (gives) declare(t, s);

        // Without the value inside `?T` being looked at twice.
        const auto part = [&] {
            if (!optional) return from;
            return follow(make(Op::SomeValue, types_.arg(whole), s, from), s);
        };
        bool none_done = false;
        const auto test = [&](NodeIdx p) -> ExprIdx { // None when it always fits
            const Span ps = at(p);
            const auto with_some = [&](ExprIdx e) {
                if (!optional || none_done) return e;
                return make(Op::And, type::Bool, ps, make(Op::IsSome, type::Bool, ps, from), e);
            };
            const auto equal = [&](Op op, ExprIdx a, ExprIdx b) {
                const ExprIdx e = make(op, type::Bool, ps, a, b);
                out_.exprs[e].tok = Tok::EqualEqual;
                return with_some(e);
            };
            switch (ast().kind(p)) {
            case NodeKind::Literal: {
                if (ast().op(p) == Tok::KwNone) return negate(make(Op::IsSome, type::Bool, ps, from), ps);
                const ExprIdx v = read(part(), ps);
                return with_some(ast().op(p) == Tok::KwTrue ? v : negate(v, ps));
            }
            case NodeKind::Number: return equal(Op::Binary, read(part(), ps), raw(p));
            case NodeKind::Text: case NodeKind::RawText: {
                const ExprIdx place_of = part();
                const ExprIdx v = expr(place_of).type == type::String ? make(Op::AsStr, type::Str, ps, place_of) : read(place_of, ps);
                return equal(Op::TextCompare, v, raw(p));
            }
            default:
                if (info(p).ref != RefKind::Case) return kNone;
                return with_some(make(Op::IsCase, type::Bool, ps, part(), 0, info(p).index));
            }
        };

        // Gives names to the parts. `back` undoes it when a guard says no.
        struct Taken {
            std::uint32_t local;
            ExprIdx place;
        };
        const auto bind = [&](NodeIdx p, std::vector<Taken>& back) {
            if (ast().kind(p) != NodeKind::CasePattern) return;
            const auto one = [&](NodeIdx name_node, ExprIdx place_of) {
                if (info(name_node).ref != RefKind::Local) return;
                const std::uint32_t l = info(name_node).index;
                const Span ps = at(name_node);
                scopes_.back().drops.push_back(l);
                const TypeId have = expr(place_of).type, want = out_.locals[l].type;
                if (have != want && kind(want) == TypeKind::View) {
                    init(l, make(Op::View, want, ps, place_of), ps);
                    return;
                }
                const ExprIdx v = read(place_of, ps);
                if (expr(v).op == Op::Move) back.push_back({l, place_of});
                init(l, v, ps);
            };
            if (info(p).ref != RefKind::Case) {
                const NodeIdx name_node = ast().children(ast().child(p, 0)).back();
                const ExprIdx inside = info(p).index == 1 ? make(Op::SomeValue, types_.arg(whole), at(p), from) : from;
                one(name_node, inside);
                return;
            }
            const NodeIdx names = ast().child(p, 1);
            if (names == kNoNode) return;
            const auto all = ast().children(names);
            for (std::size_t i = 0; i < all.size(); ++i) {
                const ExprIdx owner = part();
                const EnumDecl& e = program_.enums[types_.data(expr(owner).type)];
                const TypeId f = program_.field_type(expr(owner).type, e.cases[info(p).index].fields[i]);
                one(all[i], make(Op::CasePart, f, at(all[i]), owner, static_cast<std::uint32_t>(i), info(p).index));
            }
        };
        const auto body = [&](NodeIdx b) {
            if (ast().kind(b) == NodeKind::Block) {
                for (const NodeIdx x : ast().children(b)) statement(x);
            } else if (gives) {
                const ExprIdx v = value(b);
                if (type_of(b) == type::Never) discard(v, at(b));
                else assign(local(t, s), v, at(b));
            } else {
                scopes_.push_back({Scope::Kind::Statement});
                if (ast().kind(b) == NodeKind::Match) discard(match(b, true), at(b));
                else discard(value(b), at(b));
                close(at(b));
            }
        };

        bool guards = false;
        for (const NodeIdx arm : arms) guards = guards || ast().child(arm, 1) != kNoNode;
        const std::uint32_t label = guards ? ++labels_ : 0;

        const auto condition = [&](NodeIdx arm) {
            ExprIdx all = kNone;
            bool always = false;
            for (const NodeIdx p : ast().children(ast().child(arm, 0))) {
                const ExprIdx one = test(p);
                always = always || one == kNone;
                all = all == kNone ? one : make(Op::Or, type::Bool, at(p), all, one);
            }
            return always ? ExprIdx{kNone} : all;
        };
        const auto notice_none = [&](NodeIdx arm) {
            if (ast().child(arm, 1) != kNoNode) return;
            for (const NodeIdx p : ast().children(ast().child(arm, 0)))
                if (ast().kind(p) == NodeKind::Literal && ast().op(p) == Tok::KwNone) none_done = true;
        };

        if (!guards) {
            // One chain of if and else. The last one needs no test, because every value is covered.
            const std::function<void(std::size_t)> chain = [&](std::size_t i) {
                const NodeIdx arm = arms[i];
                const Span as_ = at(arm);
                const ExprIdx c = i + 1 == arms.size() ? ExprIdx{kNone} : condition(arm);
                const auto run_arm = [&] {
                    std::vector<Taken> back;
                    for (const NodeIdx p : ast().children(ast().child(arm, 0))) bind(p, back);
                    body(ast().child(arm, 2));
                };
                if (c == kNone) {
                    const BlockIdx b = block(run_arm, end_of(as_));
                    emit({StmtKind::Scope, DropKind::Unknown, 0, 0, 0, b, 0, 0, as_});
                    return;
                }
                const BlockIdx yes = block(run_arm, end_of(as_));
                notice_none(arm);
                const BlockIdx no = raw_block([&] { chain(i + 1); });
                branch(c, yes, no, as_);
            };
            chain(0);
        } else {
            const BlockIdx all = raw_block([&] {
                for (const NodeIdx arm : arms) {
                    const Span as_ = at(arm);
                    const NodeIdx guard = ast().child(arm, 1);
                    const ExprIdx c = condition(arm);
                    const BlockIdx b = block([&] {
                        std::vector<Taken> back;
                        for (const NodeIdx p : ast().children(ast().child(arm, 0))) bind(p, back);
                        if (guard == kNoNode) {
                            body(ast().child(arm, 2));
                            return;
                        }
                        const ExprIdx g = value(guard);
                        const BlockIdx yes = block([&] { body(ast().child(arm, 2)); }, end_of(as_));
                        // Leaving also ends what this arm gave a name.
                        const BlockIdx after = raw_block([&] { drops(scopes_.back(), as_); });
                        const std::vector<StmtIdx> ends = out_.blocks[after];
                        out_.blocks[yes].insert(out_.blocks[yes].end(), ends.begin(), ends.end());
                        out_.blocks[yes].push_back(leave_after(label, as_));
                        const BlockIdx no = raw_block([&] {
                            for (const Taken& x : back) assign(x.place, move(local(x.local, at(guard)), at(guard)), at(guard), DropKind::Never);
                        });
                        branch(g, yes, no, at(guard));
                    }, end_of(as_));
                    if (guard == kNoNode) out_.blocks[b].push_back(leave_after(label, as_));
                    notice_none(arm);
                    if (c == kNone) emit({StmtKind::Scope, DropKind::Unknown, 0, 0, 0, b, 0, 0, as_});
                    else branch(c, b, kNone, as_);
                }
                emit({StmtKind::Never, DropKind::Unknown, 0, 0, 0, 0, 0, 0, s});
            });
            emit({StmtKind::Scope, DropKind::Unknown, 0, 0, 0, all, 0, label, s});
        }
        return gives ? read(local(t, s), s) : make(Op::Unit, type::Void, s);
    }
    StmtIdx leave_after(std::uint32_t label, Span s) {
        out_.stmts.push_back({StmtKind::Leave, DropKind::Unknown, 0, 0, 0, 0, 0, label, s});
        return static_cast<StmtIdx>(out_.stmts.size() - 1);
    }

    // ---- Statements ----

    void leave_function(ExprIdx result, Span s) {
        if (result == kNone && fn_->error != type::None) result = make(Op::Ok, returned(), s, make(Op::Unit, type::Void, s));
        const BlockIdx after = raw_block([&] {
            for (std::size_t i = scopes_.size(); i-- > 0;) drops(scopes_[i], s);
        });
        emit({StmtKind::Return, DropKind::Unknown, 0, result, 0, after, 0, 0, s});
    }

    void statement(NodeIdx n) {
        const bool outer_keep = std::exchange(keep_, false);
        scopes_.push_back({Scope::Kind::Statement});
        plain_statement(n);
        close(end_of(at(n)));
        keep_ = outer_keep;
    }

    void register_local(std::uint32_t l) {
        std::size_t i = scopes_.size() - 1;
        while (i > 0 && scopes_[i].kind == Scope::Kind::Statement) --i;
        scopes_[i].drops.push_back(l);
    }

    void plain_statement(NodeIdx n) {
        const Span s = at(n);
        switch (ast().kind(n)) {
        case NodeKind::Let: case NodeKind::Var: {
            const auto names = ast().children(ast().child(n, 0));
            const NodeIdx v = ast().child(n, 2);
            if (v == kNoNode) {
                for (const NodeIdx x : names) {
                    declare(info(x).index, s);
                    register_local(info(x).index);
                }
                return;
            }
            keep_ = program_.borrows(want_of(v));
            const ExprIdx e = value(v);
            keep_ = false;
            bind_names(ast().child(n, 0), e, s, true);
            return;
        }
        case NodeKind::Assign: return assignment(n);
        case NodeKind::If: {
            const ExprIdx c = value(ast().child(n, 0));
            const BlockIdx yes = lines(ast().child(n, 1));
            const NodeIdx other = ast().child(n, 2);
            BlockIdx no = kNone;
            if (other != kNoNode) no = ast().kind(other) == NodeKind::If ? raw_block([&] { statement(other); }) : lines(other);
            branch(c, yes, no, s);
            return;
        }
        case NodeKind::While: {
            const NodeIdx test = ast().child(n, 0), body = ast().child(n, 1);
            loop([&] {
                const ExprIdx c = value(test);
                if (expr(c).op != Op::Bool || expr(c).index != 1) leave_loop_unless(c, at(test));
                nested_lines(body);
            }, s, end_of(at(body)));
            return;
        }
        case NodeKind::For: return for_loop(n);
        case NodeKind::Region: {
            const std::uint32_t r = info(ast().child(n, 0)).index;
            const NodeIdx body = ast().child(n, 1);
            const BlockIdx b = block([&] {
                init(r, make_with(Op::Builtin, type::Region, s, {}, static_cast<std::uint32_t>(Builtin::New)), s);
                scopes_.back().drops.push_back(r);
                for (const NodeIdx x : ast().children(body)) statement(x);
            }, end_of(at(body)));
            emit({StmtKind::Scope, DropKind::Unknown, 0, 0, 0, b, 0, 0, s});
            return;
        }
        case NodeKind::Return: {
            const NodeIdx v = ast().child(n, 0);
            if (v == kNoNode) return leave_function(kNone, s);
            const bool fails = info(n).index != 0;
            ExprIdx e = value(v);
            if (info(n).index == 2) e = general_error(e, s);
            if (type_of(v) == type::Never || expr(e).type == type::Void) {
                discard(e, s);
                e = kNone;
            } else if (fn_->error != type::None) {
                e = make(fails ? Op::Err : Op::Ok, returned(), s, e);
            }
            return leave_function(e, s);
        }
        case NodeKind::Break: case NodeKind::Continue: {
            for (std::size_t i = scopes_.size(); i-- > 0;) {
                drops(scopes_[i], s);
                if (scopes_[i].kind == Scope::Kind::Loop) break;
            }
            emit({ast().kind(n) == NodeKind::Break ? StmtKind::Break : StmtKind::Continue, DropKind::Unknown, 0, 0, 0, 0, 0, 0, s});
            return;
        }
        case NodeKind::Match: discard(match(n, true), s); return;
        default: discard(value(n), s); return;
        }
    }

    BlockIdx lines(NodeIdx b) {
        return block([&] {
            for (const NodeIdx x : ast().children(b)) statement(x);
        }, end_of(at(b)));
    }
    void nested_lines(NodeIdx b) { emit({StmtKind::Scope, DropKind::Unknown, 0, 0, 0, lines(b), 0, 0, at(b)}); }

    template <class F> void loop(F&& body, Span s, Span end) {
        const BlockIdx b = block(body, end, Scope::Kind::Loop);
        emit({StmtKind::Loop, DropKind::Unknown, 0, 0, 0, b, 0, 0, s});
    }
    void leave_loop_unless(ExprIdx c, Span s) {
        branch(negate(c, s), raw_block([&] {
            drops(scopes_.back(), s);
            emit({StmtKind::Break, DropKind::Unknown, 0, 0, 0, 0, 0, 0, s});
        }), kNone, s);
    }

    // Gives the names of a `let` or `for` their values. `e` is one value, or a tuple that is taken apart.
    void bind_names(NodeIdx names_node, ExprIdx e, Span s, bool in_block) {
        const auto names = ast().children(names_node);
        const auto own = [&](std::uint32_t l) {
            if (in_block) register_local(l);
            else scopes_.back().drops.push_back(l);
        };
        if (names.size() == 1) {
            const std::uint32_t l = info(names[0]).index;
            init(l, e, s);
            own(l);
            return;
        }
        const TypeId t = expr(e).type;
        const std::uint32_t h = hidden("parts", t, s, false);
        init(h, e, s);
        for (std::size_t i = 0; i < names.size(); ++i) {
            const std::uint32_t l = info(names[i]).index;
            const ExprIdx owner = follow(local(h, s), s);
            const TypeId part = types_.arg(expr(owner).type, i);
            const ExprIdx p = make(Op::Part, part, s, owner, 0, static_cast<std::uint32_t>(i));
            init(l, bound_part(p, out_.locals[l].type, s), s);
            own(l);
        }
    }
    ExprIdx bound_part(ExprIdx p, TypeId want, Span s) {
        if (kind(want) == TypeKind::View && expr(p).type != want) return make(Op::View, want, s, p);
        if (kind(want) == TypeKind::Inout && expr(p).type != want) return make(Op::Inout, want, s, p);
        return read(p, s);
    }

    void for_loop(NodeIdx n) {
        const Span s = at(n);
        const NodeIdx names = ast().child(n, 0), over = peel(ast().child(n, 1)), body = ast().child(n, 2);
        const NodeIdx first = ast().children(names)[0];
        if (ast().kind(over) == NodeKind::Range) {
            std::vector<ExprIdx> ends = in_order({step(ast().child(over, 0)), step(ast().child(over, 1))});
            const std::uint32_t l = info(first).index;
            const BlockIdx b = block([&] { for (const NodeIdx x : ast().children(body)) statement(x); }, end_of(at(body)), Scope::Kind::Loop);
            emit({StmtKind::Count, DropKind::Unknown, l, ends[0], ends[1], b, 0, 0, s});
            return;
        }
        const TypeId t = type_of(over), owner = base(t);
        if (owner == type::Pieces) {
            const std::uint32_t it = hidden("pieces", type::Pieces, s, true);
            init(it, value(over), s);
            loop([&] {
                const std::uint32_t l = info(first).index;
                declare(l, s);
                const ExprIdx more = make(Op::NextPiece, type::Bool, s, local(it, s), 0, l);
                leave_loop_unless(more, s);
                nested_lines(body);
            }, s, end_of(at(body)));
            return;
        }
        const bool changes = kind(t) == TypeKind::Inout;
        const std::uint32_t k = hidden("i", type::Usize, s, true);
        out_.locals[k].changes = false;
        if (kind(owner) == TypeKind::Map) {
            const TypeId ref = changes ? types_.make(TypeKind::Inout, {owner}) : types_.view(owner);
            const std::uint32_t m = hidden("map", ref, s, true);
            init(m, make(changes ? Op::Inout : Op::View, ref, s, place(over)), s);
            const auto names_of = ast().children(names);
            const BlockIdx b = block([&] {
                for (std::size_t i = 0; i < (program_.is_set(owner) ? 1 : 2); ++i) {
                    const std::uint32_t l = info(names_of[i]).index;
                    const ExprIdx p = make(i == 0 ? Op::MapKey : Op::MapValue, types_.arg(owner, i), s, follow(local(m, s), s),
                                           make(Op::Copy, type::Usize, s, local(k, s)));
                    init(l, bound_part(p, out_.locals[l].type, s), s);
                }
                for (const NodeIdx x : ast().children(body)) statement(x);
            }, end_of(at(body)), Scope::Kind::Loop);
            const ExprIdx len = make_with(Op::Builtin, type::Usize, s, {make(Op::View, types_.view(owner), s, follow(local(m, s), s))},
                                          static_cast<std::uint32_t>(Builtin::Len));
            emit({StmtKind::Count, DropKind::Unknown, k, usize(0, s), len, b, 0, 0, s});
            return;
        }
        const TypeId item = types_.arg(owner), slice = types_.make(TypeKind::Slice, {item});
        const TypeId ref = changes ? types_.make(TypeKind::Inout, {slice}) : types_.view(slice);
        const std::uint32_t items = hidden("items", ref, s, true);
        init(items, kind(owner) == TypeKind::Slice ? retype(raw(over), ref) : make(Op::AsSlice, ref, s, place(over)), s);
        const BlockIdx b = block([&] {
            const ExprIdx p = make(Op::Index, item, s, follow(local(items, s), s), make(Op::Copy, type::Usize, s, local(k, s)), 1);
            const auto names_of = ast().children(names);
            if (names_of.size() == 1) {
                const std::uint32_t l = info(first).index;
                init(l, bound_part(p, out_.locals[l].type, s), s);
            } else {
                const TypeId whole = changes ? types_.make(TypeKind::Inout, {item}) : types_.view(item);
                bind_names(names, make(changes ? Op::Inout : Op::View, whole, s, p), s, false);
            }
            for (const NodeIdx x : ast().children(body)) statement(x);
        }, end_of(at(body)), Scope::Kind::Loop);
        const ExprIdx len = make(Op::SliceLen, type::Usize, s, make(Op::Copy, ref, s, local(items, s)));
        emit({StmtKind::Count, DropKind::Unknown, k, usize(0, s), len, b, 0, 0, s});
    }

    // The place on the left side of an assignment.
    ExprIdx target(NodeIdx n) {
        n = peel(n);
        if (ast().kind(n) == NodeKind::Name && !info(n).narrowed) {
            const ExprIdx p = local(info(n).index, at(n));
            return kind(expr(p).type) == TypeKind::Inout ? follow(p, at(n)) : p;
        }
        return place(n);
    }
    // A place that is used twice, or whose old value ends, is looked up once.
    ExprIdx once(ExprIdx p, Span s) {
        ExprIdx x = p;
        while (expr(x).op == Op::Field) x = expr(x).a;
        if (expr(x).op == Op::Local) return p;
        if (expr(x).op == Op::Deref && expr(expr(x).a).op == Op::Copy && expr(expr(expr(x).a).a).op == Op::Local) return p;
        const TypeId ref = types_.make(TypeKind::Inout, {expr(p).type});
        const std::uint32_t h = hidden("slot", ref, s, true);
        init(h, make(Op::Inout, ref, s, p), s);
        return follow(local(h, s), s);
    }

    void assignment(NodeIdx n) {
        const Span s = at(n);
        const NodeIdx l = ast().child(n, 0), r = ast().child(n, 1);
        const Tok op = ast().op(n);
        if (op == Tok::Equal && ast().kind(l) == NodeKind::Tuple) {
            const std::uint32_t h = hidden("parts", type_of(r), s, false);
            init(h, value(r), s);
            const auto targets = ast().children(l);
            for (std::size_t i = 0; i < targets.size(); ++i) {
                const ExprIdx p = make(Op::Part, types_.arg(type_of(r), i), s, local(h, s), 0, static_cast<std::uint32_t>(i));
                put(target(targets[i]), move(p, s), s);
            }
            return;
        }
        ExprIdx v = value(r);
        if (!simple(r) || (may_stop(r) && may_stop(l))) v = settle(v);
        if (op == Tok::Equal) return put(target(l), v, s);
        const ExprIdx p = once(target(l), s);
        const TypeId t = expr(p).type;
        const ExprIdx e = make(Op::Binary, t, s, make(Op::Copy, t, s, p), v);
        out_.exprs[e].tok = plain_operator(op);
        assign(p, e, s);
    }
    void put(ExprIdx p, ExprIdx v, Span s) {
        if (needs_drop(expr(p).type)) p = once(p, s);
        assign(p, v, s);
    }
    static Tok plain_operator(Tok op) {
        switch (op) {
        case Tok::PlusEqual: return Tok::Plus;
        case Tok::MinusEqual: return Tok::Minus;
        case Tok::StarEqual: return Tok::Star;
        case Tok::SlashEqual: return Tok::Slash;
        case Tok::PercentEqual: return Tok::Percent;
        case Tok::PlusWrapEqual: return Tok::PlusWrap;
        case Tok::MinusWrapEqual: return Tok::MinusWrap;
        case Tok::StarWrapEqual: return Tok::StarWrap;
        case Tok::ShiftLeftEqual: return Tok::ShiftLeft;
        case Tok::ShiftRightEqual: return Tok::ShiftRight;
        case Tok::AmpEqual: return Tok::Amp;
        case Tok::PipeEqual: return Tok::Pipe;
        default: return Tok::Caret;
        }
    }

    Program& program_;
    TypeTable& types_;
    const SourceManager& sources_;
    const Interner& names_;
    DiagnosticEngine quiet_; // numbers and texts were checked before
    const FnDecl* fn_ = nullptr;
    std::uint32_t module_ = 0;
    std::vector<TypeId> params_, with_;
    Function out_;
    std::vector<StmtIdx>* list_ = nullptr;
    std::vector<Scope> scopes_;
    ExprIdx region_ = kNone; // of the `using` around the next value
    bool keep_ = false;      // hidden values live as long as the block
    std::uint32_t labels_ = 0;
};

} // namespace

std::vector<Function> lower(Program& program, const SourceManager& sources, const Interner& names) {
    std::vector<Function> out;
    Lowerer lowerer(program, sources, names);
    for (std::uint32_t i = 0; i < program.functions.size(); ++i) {
        if (program.functions[i].header == kNoIndex) out.push_back(lowerer.run(i));
        else out.emplace_back().decl = i; // it has no body
    }
    return out;
}

} // namespace gijk::hir
