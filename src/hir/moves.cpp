// Which variables have a value, at every point of a function.
#include "hir/hir.hpp"

#include <map>
#include <set>

namespace gijk::hir {
namespace {

// What may be true of a variable. Several bits mean: it depends on the path.
constexpr std::uint8_t kUnset = 1, kLive = 2, kMoved = 4;
// One entry for each local. All zero: this point cannot be reached.
using State = std::vector<std::uint8_t>;

void join(State& into, const State& other) {
    for (std::size_t i = 0; i < into.size(); ++i) into[i] = static_cast<std::uint8_t>(into[i] | other[i]);
}

class Moves {
public:
    Moves(Program& program, const Interner& names, Function& f, DiagnosticEngine& diag)
        : program_(program), names_(names), f_(f), diag_(diag) {}

    void run() {
        for (LocalVar& l : f_.locals) l.flag = false; // this may be the second time
        now_.assign(f_.locals.size(), kUnset);
        for (std::size_t i = 0; i < f_.locals.size(); ++i)
            if (f_.locals[i].is_param) now_[i] = kLive;
        reached_ = true;
        block(f_.body);
    }

private:
    struct Loop {
        State breaks, continues;
    };

    void stop() { // the code after this point is not reached from here
        now_.assign(now_.size(), 0);
        reached_ = false;
    }
    void meet(const State& other, bool other_reached) {
        join(now_, other);
        reached_ = reached_ || other_reached;
    }
    static bool any(const State& s) {
        for (const std::uint8_t v : s)
            if (v != 0) return true;
        return false;
    }

    void block(BlockIdx b) {
        for (const StmtIdx s : std::vector<StmtIdx>(f_.blocks[b])) statement(f_.stmts[s]);
    }

    void set(std::uint32_t local) { if (reached_) now_[local] = kLive; }

    void statement(Stmt& s) {
        switch (s.kind) {
        case StmtKind::None: return;
        case StmtKind::Declare: if (reached_) now_[s.local] = kUnset; return;
        case StmtKind::Init: value(s.a); set(s.local); return;
        case StmtKind::Assign: assign(s); return;
        case StmtKind::Eval: value(s.a); return;
        case StmtKind::If: {
            value(s.a);
            const State before = now_;
            const bool was = reached_;
            block(s.then);
            const State yes = now_;
            const bool yes_reached = reached_;
            now_ = before;
            reached_ = was;
            block(s.other);
            meet(yes, yes_reached);
            return;
        }
        case StmtKind::Loop: loop([&] { block(s.then); }, false); return;
        case StmtKind::Count:
            value(s.a);
            value(s.b);
            loop([&] {
                set(s.local);
                block(s.then);
            }, true);
            return;
        case StmtKind::Break: join(loops_.back().breaks, now_); stop(); return;
        case StmtKind::Continue: join(loops_.back().continues, now_); stop(); return;
        case StmtKind::Return:
            if (s.a != kNone) value(s.a);
            block(s.then);
            stop();
            return;
        case StmtKind::Drop: {
            const std::uint8_t v = now_[s.local];
            if (final_) {
                LocalVar& l = f_.locals[s.local];
                s.drop = (v & kLive) == 0 || !l.tracked ? DropKind::Never : v == kLive ? DropKind::Always : DropKind::IfLive;
                if (s.drop == DropKind::IfLive) l.flag = true;
            }
            if (reached_) now_[s.local] = kUnset;
            return;
        }
        case StmtKind::Scope:
            if (s.label == 0) return block(s.then);
            leaves_[s.label] = State(now_.size(), 0);
            block(s.then);
            meet(leaves_[s.label], any(leaves_[s.label]));
            return;
        case StmtKind::Leave: join(leaves_[s.label], now_); stop(); return;
        case StmtKind::Never: stop(); return;
        }
    }

    template <class F> void loop(F&& body, bool may_skip) {
        const bool last = final_;
        State entry = now_;
        const bool was = reached_;
        final_ = false;
        for (;;) { // until another round brings nothing new
            now_ = entry;
            reached_ = was;
            loops_.push_back({State(now_.size(), 0), State(now_.size(), 0)});
            body();
            State next = entry;
            join(next, now_);
            join(next, loops_.back().continues);
            loops_.pop_back();
            if (next == entry) break;
            entry = std::move(next);
        }
        final_ = last;
        now_ = entry;
        reached_ = was;
        loops_.push_back({State(now_.size(), 0), State(now_.size(), 0)});
        body();
        join(now_, loops_.back().continues);
        State after = loops_.back().breaks;
        loops_.pop_back();
        if (may_skip) {
            join(after, now_);
            join(after, entry);
        }
        reached_ = any(after) || (may_skip && was);
        now_ = std::move(after);
    }

    void assign(Stmt& s) {
        value(s.b);
        const std::uint32_t whole = whole_variable(s.a);
        const Expr& p = f_.exprs[s.a];
        if (whole == kNoRoot) {
            const std::uint32_t root = root_of(s.a);
            if (root != kNoRoot && f_.locals[root].hidden) { // a part goes back to where it was
                set(root);
                return;
            }
            place(s.a);
            if (final_ && s.drop == DropKind::Unknown) s.drop = needs_drop(p.type) ? DropKind::Always : DropKind::Never;
            return;
        }
        const std::uint8_t v = now_[whole];
        LocalVar& l = f_.locals[whole];
        if (final_) {
            if (l.set_once && reached_ && v != kUnset && once(p.span)) diag_.report(msg("E0313"), p.span, {l.name}).note(0, l.at);
            s.drop = !needs_drop(p.type) || (v & kLive) == 0 ? DropKind::Never : v == kLive ? DropKind::Always : DropKind::IfLive;
            if (s.drop == DropKind::IfLive) l.flag = true;
        }
        set(whole);
    }
    // The variable that a place is all of. For an `inout` parameter, the variable of the caller: its value can end
    // early together with a region, and then there is nothing to drop before the next one.
    std::uint32_t whole_variable(ExprIdx e) const {
        const Expr& x = f_.exprs[e];
        return x.op == Op::Local ? x.index : f_.caller_variable(e);
    }

    bool needs_drop(TypeId t) { return !program_.is_copy(t); }
    bool once(Span s) { return told_.emplace(s.start, s.end).second; }

    static constexpr std::uint32_t kNoRoot = kNoIndex;
    // The variable that a place is a part of; none behind a view.
    std::uint32_t root_of(ExprIdx e) const {
        for (;;) {
            const Expr& x = f_.exprs[e];
            switch (x.op) {
            case Op::Local: return x.index;
            case Op::Field: case Op::Part: case Op::CasePart: case Op::SomeValue: case Op::OkValue: case Op::ErrValue: e = x.a; break;
            default: return kNoRoot;
            }
        }
    }

    // Everything that a place needs: the variable must have a value.
    void place(ExprIdx e) {
        const Expr x = f_.exprs[e];
        switch (x.op) {
        case Op::Local: use(x.index, x.span); return;
        case Op::Deref:
            if (const std::uint32_t p = f_.caller_variable(e); p != kNoRoot) use(p, x.span);
            value(x.a);
            return;
        case Op::Index: case Op::MapKey: case Op::MapValue:
            place(x.a);
            value(x.b);
            return;
        default: place(x.a); return;
        }
    }

    void use(std::uint32_t local, Span at) {
        const std::uint8_t v = now_[local];
        if (final_ && reached_) now_[local] = kLive; // one mistake gives one message
        const LocalVar& l = f_.locals[local];
        if (!final_ || !reached_ || v == kLive || l.hidden || !once(at)) return;
        if ((v & kMoved) == 0) {
            diag_.report(msg("E0311"), at, {l.name}).note(0, l.at);
            return;
        }
        const Span moved = moved_at_[local];
        const bool same = moved == at;
        Diagnostic& d = diag_.report(same ? msg("E0312") : msg("E0310"), at, {l.name, type_name(program_, names_, l.type)});
        if (!same) d.note(0, moved);
        if (program_.copies(l.type)) d.fix({moved.file, moved.end, moved.end}, ".copy()");
        else d.fix({moved.file, moved.end, moved.end}, "");
    }

    void move(const Expr& e) {
        const Expr& p = f_.exprs[e.a];
        const std::uint32_t root = root_of(e.a);
        const bool whole = p.op == Op::Local || (p.op == Op::SomeValue && f_.exprs[p.a].op == Op::Local);
        if (root != kNoRoot && f_.locals[root].hidden && !whole_field_of_temporary(e.a)) {
            if (reached_) now_[root] = kMoved;
            return;
        }
        place(e.a);
        if (!whole || root == kNoRoot) {
            if (final_ && reached_ && once(e.span)) {
                Diagnostic& d = diag_.report(msg("E0314"), e.span, {type_name(program_, names_, e.type)});
                if (program_.copies(e.type)) d.fix({e.span.file, e.span.end, e.span.end}, ".copy()");
            }
            return;
        }
        if (reached_) {
            now_[root] = kMoved;
            moved_at_[root] = p.span;
        }
    }
    // `f().name`: the rest of the hidden value would be lost.
    bool whole_field_of_temporary(ExprIdx e) const {
        for (;;) {
            const Expr& x = f_.exprs[e];
            if (x.op == Op::Field) return true;
            if (x.op == Op::Local) return false;
            e = x.a;
        }
    }

    void value(ExprIdx e) {
        if (e == kNone) return;
        const Expr x = f_.exprs[e];
        switch (x.op) {
        case Op::None: case Op::Unit: case Op::Int: case Op::Float: case Op::Bool: case Op::Text: case Op::Empty: return;
        case Op::Local: case Op::Field: case Op::Part: case Op::CasePart: case Op::SomeValue: case Op::OkValue: case Op::ErrValue:
        case Op::Deref: case Op::Index: case Op::MapKey: case Op::MapValue:
            return place(e);
        case Op::Copy: case Op::View: case Op::Inout: case Op::AsStr: case Op::AsSlice: case Op::IsSome: case Op::IsOk: case Op::IsCase:
            return place(x.a);
        case Op::Move: return move(x);
        case Op::OrElse:
            place(x.a);
            value(x.b);
            return;
        case Op::NextPiece:
            place(x.a);
            set(x.index);
            return;
        default:
            value(x.a);
            value(x.b);
            value(x.c);
            for (std::uint32_t i = 0; i < x.count; ++i) value(f_.args[x.first + i]);
        }
    }

    Program& program_;
    const Interner& names_;
    Function& f_;
    DiagnosticEngine& diag_;
    State now_;
    bool reached_ = true;
    bool final_ = true; // false while a loop is still being explored
    std::vector<Loop> loops_;
    std::map<std::uint32_t, State> leaves_;
    std::map<std::uint32_t, Span> moved_at_;
    std::set<std::pair<std::uint32_t, std::uint32_t>> told_;
};

} // namespace

void check_moves(Program& program, const Interner& names, std::vector<Function>& functions, DiagnosticEngine& diag) {
    for (Function& f : functions) Moves(program, names, f, diag).run();
}

} // namespace gijk::hir
