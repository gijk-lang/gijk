// The rules of proofs/Model.lean for whole Gijk programs. Comments that start with "  | " quote the matching lines of
// the function `check` there.
//
// What Gijk has and the model does not have is handled in the strict direction:
// - A view can look at one part of a variable. Two different fields are separate, two indexes are not.
// - `inout` can be a local variable or a result. It counts as a view that can also change what it looks at.
// - break, continue, return and try leave a block early. What holds there is joined like the two ways of an `if`.
#include "verify/region_checker.hpp"

#include "verify/regions.hpp"

#include <algorithm>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

namespace gijk::verify {
namespace {

using hir::BlockIdx;
using hir::DropKind;
using hir::Expr;
using hir::ExprIdx;
using hir::Function;
using hir::kNone;
using hir::LocalVar;
using hir::Op;
using hir::Stmt;
using hir::StmtIdx;
using hir::StmtKind;

using LocalIdx = std::uint32_t;
using Locals = std::vector<LocalIdx>;

void add_to(Locals& all, LocalIdx l) {
    if (std::find(all.begin(), all.end(), l) == all.end()) all.push_back(l);
}
void add_to(Locals& all, const Locals& more) {
    for (const LocalIdx l : more) add_to(all, l);
}

// inductive Own
//   | var (x : Nat)     -- the view borrows local variable x
//   | par (j : Nat)     -- the view is view parameter j
struct Own {
    bool par = false;
    LocalIdx index = 0;
    std::vector<std::uint32_t> path; // the fields that lead to the part; empty: all of it

    bool same_root(const Own& o) const { return par == o.par && index == o.index; }
    // One is a part of the other.
    bool overlaps(const Own& o) const {
        const std::size_t both = std::min(path.size(), o.path.size());
        return same_root(o) && std::equal(path.begin(), path.begin() + static_cast<std::ptrdiff_t>(both), o.path.begin());
    }
    friend auto operator<=>(const Own&, const Own&) = default;
};
using Owns = std::vector<Own>;

void add_to(Owns& all, const Own& o) {
    if (std::find(all.begin(), all.end(), o) == all.end()) all.push_back(o);
}
void add_to(Owns& all, const Owns& more) {
    for (const Own& o : more) add_to(all, o);
}
bool same_roots(const Owns& a, const Owns& b) {
    const auto inside = [](const Owns& x, const Owns& y) {
        return std::all_of(x.begin(), x.end(), [&](const Own& o) {
            return std::any_of(y.begin(), y.end(), [&](const Own& p) { return o.same_root(p); });
        });
    };
    return inside(a, b) && inside(b, a);
}

// Why a variable cannot be used.
struct Why {
    enum class Kind : std::uint8_t {
        Unset,   // no value yet, or moved: hir::check_moves reports it
        Changed, // it looks at something that changed
        Moved,   // it looks at something that was given away
        Ends,    // it looks at something that ended
        Region,  // its region ended
        Reset,   // its region was reset
        Regions, // its region depends on the path
        Paths,   // what it looks at depends on the path
    } kind = Kind::Unset;
    Span at;              // where that happened
    Own owner;            // Changed, Moved, Ends: what it looked at
    LocalIdx region = 0;  // Region, Reset: the variable of the region block
};

struct Value {
    Regions in;            // of the parts that own memory
    Owns owns;             // what the parts that look at something look at
    Locals via;            // the variables that this view was made from
    ExprIdx made = kNone;  // the code with `using` that made it, when that is known
};

// One variable. In the model it is in `St.s` or `St.w` when it is usable.
struct Var {
    bool usable = false;
    Value value;
    // Every region that its memory may be in, also when it is not usable any more. Empty: nothing to drop.
    std::vector<Sym> holds;
    Span set_at; // where it got this value
    Why why;
};

struct State {
    std::vector<Var> vars;
    bool reached = true;
};

struct Place {
    Owns at;    // where it can be
    Owns held;  // what a value there looks at, when its type is a view or has views inside
    Locals via; // the variables that lead there
    Locals held_via;
    bool open = true; // another field makes it more exact
};

// A change or a move inside an expression.
struct Touch {
    Own what;
    Locals via;
    Span at;
    bool moved;
};

class Checker {
public:
    Checker(Program& program, const SourceManager& sources, const Interner& names, Function& f, DiagnosticEngine& diag)
        : program_(program), types_(program.types), sources_(sources), names_(names), f_(f), decl_(program.functions[f.decl]), diag_(diag) {}

    // def startSt (fn : Fn) : St :=
    //   ⟨(List.range fn.nby).map (fun i => (i, [Sym.arg i])) ++
    //    (List.range fn.nin).map (fun i => (fn.nby + i, [Sym.dest])),
    //    (List.range fn.nvw).map fun j => (j, Own.par j)⟩
    void run() {
        now_.vars.resize(f_.locals.size());
        for (LocalIdx i = 0; i < f_.locals.size(); ++i) {
            if (!f_.locals[i].is_param) continue;
            const TypeId t = f_.locals[i].type;
            Value v;
            if (is_region_param(i)) v.in = Sym{Sym::Kind::Reg, i};
            else if (f_.locals[i].is_inout) v.in = Sym{Sym::Kind::Dest, 0};
            else if (owns_memory(t)) v.in = Sym{Sym::Kind::Arg, i};
            if (program_.borrows(t)) v.owns = {{true, i, {}}};
            set(i, v, f_.locals[i].at);
        }
        levels_.assign(f_.locals.size(), 0);
        find_levels(f_.body, 0);
        const Span whole = program_.modules[decl_.module].ast.span(decl_.node);
        block(f_.body);
        if (now_.reached) leave_function({whole.file, whole.end == 0 ? 0 : whole.end - 1, whole.end});
        now_.reached = true;
        std::sort(missing_.begin(), missing_.end());
        if (!missing_.empty()) report_from(missing_, missing_at_);
        insert_drops();
    }

private:
    struct Loop {
        std::vector<State> breaks, continues;
    };

    // ---- Types ----

    bool owns_memory(TypeId t) const { return !program_.is_copy(t); }
    bool is_region_param(LocalIdx i) const {
        const TypeId t = f_.locals[i].type;
        return f_.locals[i].is_param && types_.kind(t) == TypeKind::Inout && types_.arg(t) == type::Region;
    }
    bool is_region_ref(TypeId t) const { return types_.kind(t) == TypeKind::Inout && types_.arg(t) == type::Region; }
    bool is_inout(TypeId t) const { return types_.kind(t) == TypeKind::Inout && !is_region_ref(t); }

    // ---- State ----

    void stop() { now_.reached = false; }

    // def setVar (S : St) (x : Nat) (r : List Sym) : St :=
    //   let K := kill S x; ⟨(x, r) :: K.s, K.w⟩
    void set(LocalIdx l, Value v, Span at) {
        if (!now_.reached) return;
        kill({false, l, {}}, {}, {Why::Kind::Changed, at, {false, l, {}}, 0});
        for (Var& other : now_.vars) std::erase(other.value.via, l);
        Var& x = now_.vars[l];
        x.usable = true;
        x.holds = v.in.all();
        x.value = std::move(v);
        x.set_at = at;
    }
    void lose(LocalIdx l, Why why) {
        now_.vars[l].usable = false;
        now_.vars[l].why = std::move(why);
    }
    // def killW (w : List (Nat × Own)) (x : Nat) : List (Nat × Own) :=
    //   w.filter fun e => decide (e.2 ≠ .var x)
    // `via` are the views that lead to the change. They stay right: an `inout` never moves what it is a part of.
    void kill(const Own& what, const Locals& via, const Why& why) {
        for (LocalIdx l = 0; l < now_.vars.size(); ++l) {
            Var& v = now_.vars[l];
            if (!v.usable || v.value.owns.empty() || std::find(via.begin(), via.end(), l) != via.end()) continue;
            // An `inout` parameter is a view of the caller's variable, and that never goes away here.
            if (f_.locals[l].is_param && what.par && what.index == l) continue;
            for (const Own& o : v.value.owns) {
                if (!o.overlaps(what)) continue;
                lose(l, why);
                v.why.owner = o;
                break;
            }
        }
    }
    void change(const Owns& what, const Locals& via, Span at) {
        if (!now_.reached) return;
        for (const Own& o : what) {
            touches_.push_back({o, via, at, false});
            kill(o, via, {Why::Kind::Changed, at, o, 0});
        }
    }

    // def meet (A B : St) : St :=
    //   norm (A.s.filter fun e => B.s.contains e) (A.w.filter fun e => B.w.contains e)
    void meet(State& a, const State& b) {
        if (!b.reached) return;
        if (!a.reached) {
            a = b;
            return;
        }
        for (LocalIdx l = 0; l < a.vars.size(); ++l) {
            Var& x = a.vars[l];
            const Var& y = b.vars[l];
            for (const Sym s : y.holds)
                if (std::find(x.holds.begin(), x.holds.end(), s) == x.holds.end()) x.holds.push_back(s);
            std::sort(x.holds.begin(), x.holds.end());
            if (!x.usable || !y.usable) {
                if (x.usable || (x.why.kind == Why::Kind::Unset && !y.usable)) x.why = y.why;
                x.usable = false;
                continue;
            }
            const bool hidden = f_.locals[l].hidden; // no name: nothing in the model stands for it
            if (x.value.in != y.value.in) {
                if (hidden) x.value.in.add(y.value.in);
                else x.usable = false, x.why = {Why::Kind::Regions, y.set_at, {}, 0};
            }
            // A text in the program itself has no owner, so it goes together with everything.
            if (x.usable && !hidden && !x.value.owns.empty() && !y.value.owns.empty() && !same_roots(x.value.owns, y.value.owns))
                x.usable = false, x.why = {Why::Kind::Paths, y.set_at, {}, 0};
            add_to(x.value.owns, y.value.owns);
            std::sort(x.value.owns.begin(), x.value.owns.end());
            std::erase_if(x.value.via, [&](LocalIdx v) { return std::find(y.value.via.begin(), y.value.via.end(), v) == y.value.via.end(); });
            if (x.value.made != y.value.made) x.value.made = kNone;
        }
    }
    static bool same(const State& a, const State& b) {
        for (std::size_t l = 0; l < a.vars.size(); ++l) {
            const Var &x = a.vars[l], &y = b.vars[l];
            if (x.usable != y.usable || x.holds != y.holds) return false;
            if (x.usable && (x.value.in != y.value.in || x.value.owns != y.value.owns || x.value.via != y.value.via)) return false;
        }
        return a.reached == b.reached;
    }

    // ---- Statements ----

    // How many region blocks are around each region block.
    void find_levels(BlockIdx b, std::uint32_t depth) {
        for (const StmtIdx i : f_.blocks[b]) {
            const Stmt& s = f_.stmts[i];
            if (s.kind == StmtKind::Init && f_.locals[s.local].type == type::Region) levels_[s.local] = depth++;
            if (s.then != kNone) find_levels(s.then, depth);
            if (s.other != kNone) find_levels(s.other, depth);
        }
    }

    //   | d, S, .seq a b => match check R P nreg d S a with
    //     | some S1 => check R P nreg d S1 b
    //     | none => none
    void block(BlockIdx b) {
        for (const StmtIdx s : f_.blocks[b]) {
            at_ = s;
            touches_.clear();
            statement(f_.stmts[s]);
        }
        // Variables that need no Drop end here too.
        if (now_.reached)
            for (const StmtIdx i : f_.blocks[b]) {
                const Stmt& s = f_.stmts[i];
                if (s.kind == StmtKind::Init || s.kind == StmtKind::Declare)
                    kill({false, s.local, {}}, {}, {Why::Kind::Ends, f_.locals[s.local].at, {false, s.local, {}}, 0});
            }
    }

    void statement(const Stmt& s) {
        switch (s.kind) {
        case StmtKind::None: return;
        case StmtKind::Declare:
            if (now_.reached) lose(s.local, {});
            return;
        case StmtKind::Init: {
            if (f_.locals[s.local].type == type::Region) {
                const std::uint32_t level = levels_[s.local];
                open_.resize(level);
                open_.push_back(s.local);
                now_.vars[s.local] = {true, {}, {}, s.span, {}};
                return;
            }
            Value v = value(s.a);
            set(s.local, std::move(v), f_.exprs[s.a].span);
            return;
        }
        case StmtKind::Assign: assign(s); return;
        case StmtKind::Eval: value(s.a); return;
        case StmtKind::If: {
            //   | d, S, .ite a b => match check R P nreg d S a, check R P nreg d S b with
            //     | some A, some B => some (meet A B)
            //     | _, _ => none
            value(s.a);
            const State before = now_;
            block(s.then);
            State yes = std::exchange(now_, before);
            block(s.other);
            meet(yes, now_);
            now_ = std::move(yes);
            return;
        }
        case StmtKind::Loop: loop([&] { block(s.then); }, false); return;
        case StmtKind::Count:
            value(s.a);
            value(s.b);
            loop([&] {
                set(s.local, {}, s.span);
                block(s.then);
            }, true);
            return;
        case StmtKind::Break: loops_.back().breaks.push_back(now_); stop(); return;
        case StmtKind::Continue: loops_.back().continues.push_back(now_); stop(); return;
        case StmtKind::Return:
            if (s.a != kNone) returned(value(s.a), s.a);
            block(s.then);
            if (now_.reached) leave_function(s.span);
            stop();
            return;
        case StmtKind::Drop: drop(s); return;
        case StmtKind::Scope:
            if (s.label == 0) return block(s.then);
            leaves_[s.label].clear();
            block(s.then);
            for (const State& other : leaves_[s.label]) meet(now_, other);
            return;
        case StmtKind::Leave: leaves_[s.label].push_back(now_); stop(); return;
        case StmtKind::Never: stop(); return;
        }
    }

    // def loopSt (f : St → Option St) : Nat → St → Option St
    //   | n+1, S => match f S with
    //     | some A => if sub S A then some S else loopSt f n (meet S A)
    //     | none => none
    template <class F> void loop(F&& body, bool may_skip) {
        const bool last = final_;
        State entry = now_;
        final_ = false;
        for (;;) {
            now_ = entry;
            loops_.emplace_back();
            body();
            State next = entry;
            meet(next, now_);
            for (const State& s : loops_.back().continues) meet(next, s);
            loops_.pop_back();
            if (same(next, entry)) break;
            entry = std::move(next);
        }
        final_ = last;
        now_ = entry;
        loops_.emplace_back();
        body();
        const Loop done = std::move(loops_.back());
        loops_.pop_back();
        State after = entry;
        if (!may_skip) after.reached = false;
        for (const State& s : done.breaks) meet(after, s);
        now_ = std::move(after);
    }

    void drop(const Stmt& s) {
        if (!now_.reached) return;
        if (f_.locals[s.local].type == type::Region) return end_region(s.local, s.span, false);
        const Own whole = f_.locals[s.local].is_inout ? Own{true, s.local, {}} : Own{false, s.local, {}};
        kill(whole, {}, {Why::Kind::Ends, s.span, whole, 0});
        lose(s.local, {});
        now_.vars[s.local].holds.clear();
    }

    //   | d, S, .region a => match check R P nreg (d+1) S a with
    //     | some A => some (norm (A.s.filter fun e => e.2.all fun s => outlives s (.loc d) && decide (s ≠ .loc d)) A.w)
    //   | d, S, .reset k =>
    //     if k < d then
    //       if R.deepReset then
    //         some (norm (S.s.filter fun e => e.2.all fun s => outlives s (.loc k) && decide (s ≠ .loc k)) S.w)
    void end_region(LocalIdx region, Span at, bool reset) {
        const Sym k{Sym::Kind::Loc, levels_[region]};
        const auto stays = [&](Sym s) { return outlives(s, k) && s != k; };
        const Why why{reset ? Why::Kind::Reset : Why::Kind::Region, at, {}, region};
        for (LocalIdx l = 0; l < now_.vars.size(); ++l) {
            Var& v = now_.vars[l];
            const LocalVar& var = f_.locals[l];
            // The memory is still there now, so this is the moment to end the values in it.
            if (!std::all_of(v.holds.begin(), v.holds.end(), stays)) {
                if (final_ && var.tracked && needs_end(l)) early_drops_[at_].insert(l);
                v.holds.clear();
            }
            if (!v.usable || std::all_of(v.value.in.all().begin(), v.value.in.all().end(), stays)) continue;
            const Own whole{var.is_inout, l, {}};
            lose(l, why);
            kill(whole, {}, why);
        }
        if (!reset) lose(region, {});
    }
    bool needs_end(LocalIdx l) {
        const LocalVar& v = f_.locals[l];
        if (v.is_inout) return v.is_param && owns_memory(types_.arg(v.type));
        return owns_memory(v.type);
    }
    void insert_drops() {
        if (early_drops_.empty()) return;
        for (std::vector<StmtIdx>& b : f_.blocks) {
            std::vector<StmtIdx> out;
            for (const StmtIdx s : b) {
                if (const auto it = early_drops_.find(s); it != early_drops_.end())
                    for (auto l = it->second.rbegin(); l != it->second.rend(); ++l) { // the last one first
                        Stmt d;
                        d.kind = StmtKind::Drop;
                        d.local = *l;
                        d.span = f_.stmts[s].span;
                        f_.stmts.push_back(d);
                        out.push_back(static_cast<StmtIdx>(f_.stmts.size() - 1));
                    }
                out.push_back(s);
            }
            b = std::move(out);
        }
    }

    void assign(const Stmt& s) {
        Value v = value(s.b);
        const Expr& to = f_.exprs[s.a];
        const Span at = f_.exprs[s.b].span;
        if (to.op == Op::Local) return set(to.index, std::move(v), at);
        if (const LocalIdx p = f_.caller_variable(s.a); p != kNoIndex) { // like a variable of this function
            change({{true, p, {}}}, {p}, s.span);
            if (!now_.reached) return;
            Var& x = now_.vars[p];
            x.usable = true;
            x.set_at = at;
            if (!owns_memory(to.type)) return; // a number stays where the caller has it, on every path
            x.holds = v.in.all();
            x.value.in = v.in;
            x.value.made = v.made;
            return;
        }
        if (const LocalIdx root = root_of(s.a); root != kNoIndex && f_.locals[root].hidden && !now_.vars[root].usable) {
            set(root, std::move(v), at); // a part goes back to where it was
            return;
        }
        const Place p = where(s.a);
        store(v, s.b, p.at, to.span);
        if (!now_.reached) return;
        for (const Own& o : p.at)
            if (!o.par) add_to(now_.vars[o.index].value.owns, v.owns);
        change(p.at, p.via, s.span);
    }
    LocalIdx root_of(ExprIdx e) const {
        for (;;) {
            const Expr& x = f_.exprs[e];
            switch (x.op) {
            case Op::Local: return x.index;
            case Op::Field: case Op::Part: case Op::CasePart: case Op::SomeValue: case Op::OkValue: case Op::ErrValue: e = x.a; break;
            default: return kNoIndex;
            }
        }
    }

    // ---- Places ----

    Place where(ExprIdx i) {
        const Expr e = f_.exprs[i];
        const auto inside = [&](std::uint32_t step) {
            Place p = where(e.a);
            if (p.open)
                for (Own& o : p.at) o.path.push_back(step);
            return p;
        };
        switch (e.op) {
        case Op::Local: {
            use(e.index, e.span);
            const Value& v = now_.vars[e.index].value;
            Place p;
            p.at = {{false, e.index, {}}};
            p.held = v.owns;
            p.held_via = v.via;
            add_to(p.held_via, e.index);
            return p;
        }
        case Op::Field: case Op::Part: return inside(e.index);
        case Op::CasePart: return inside((e.index << 16) | e.b);
        case Op::SomeValue: case Op::OkValue: case Op::ErrValue: return where(e.a);
        case Op::Deref: {
            const Value v = value(e.a);
            Place p;
            p.at = v.owns;
            p.via = v.via;
            for (const Own& o : v.owns)
                if (!o.par) add_to(p.held, now_.vars[o.index].value.owns);
                else if (program_.borrows(e.type)) add_to(p.held, o);
            return p;
        }
        case Op::Index: case Op::MapKey: case Op::MapValue: { // two indexes may be the same
            Place p = where(e.a);
            value(e.b);
            p.open = false;
            return p;
        }
        default: { // a value without a place
            const Value v = value(i);
            return {{}, v.owns, {}, v.via, false};
        }
        }
    }
    Regions regions_of(const Owns& at) const {
        Regions out;
        for (const Own& o : at) out.add(now_.vars[o.index].value.in);
        return out;
    }

    // ---- Values ----

    //   | _, S, .use x => match look S.s x with
    //     | some _ => some S
    //     | none => none
    //   | _, S, .useV v => match look S.w v with
    //     | some _ => some S
    //     | none => none
    void use(LocalIdx l, Span at) {
        if (!now_.reached || now_.vars[l].usable) return;
        const Why why = now_.vars[l].why;
        if (why.kind == Why::Kind::Unset) return;
        if (final_) {
            report_use(l, at, why);
            now_.vars[l].usable = true; // one mistake gives one message
        }
    }

    Value value(ExprIdx i) {
        if (i == kNone) return {};
        Value v = make(i);
        const TypeId t = f_.exprs[i].type;
        if (!owns_memory(t)) v.in = {}, v.made = kNone; // a plain value copies
        if (!program_.borrows(t)) v.owns.clear(), v.via.clear();
        return v;
    }

    // Values that are parts of one expression. A later one must not end what an earlier one looks at.
    std::vector<Value> values(const std::vector<ExprIdx>& all) {
        std::vector<Value> out;
        for (const ExprIdx e : all) {
            const std::size_t before = touches_.size();
            out.push_back(value(e));
            for (std::size_t j = 0; j + 1 < out.size(); ++j)
                for (std::size_t t = before; t < touches_.size(); ++t) {
                    const Touch touch = touches_[t];
                    if (!looks_at(out[j].owns, touch.what)) continue;
                    if (touch.moved) report_overlap(all[j], touch.at, touch.what, false);
                    else if (!is_inout(f_.exprs[all[j]].type)) report_overlap(all[j], touch.at, touch.what, false);
                }
        }
        return out;
    }
    static bool looks_at(const Owns& all, const Own& what) {
        return std::any_of(all.begin(), all.end(), [&](const Own& o) { return o.overlaps(what); });
    }
    //   | _, S, .both x y z => match look S.s y, look S.s z with
    //     | some a, some b => if y ≠ z then some (setVar (kill (kill S y) z) x (join a b)) else none
    //     | _, _ => none
    static Value together(const std::vector<Value>& all) {
        Value out;
        for (const Value& v : all) {
            out.in.add(v.in);
            add_to(out.owns, v.owns);
            add_to(out.via, v.via);
        }
        return out;
    }
    std::vector<ExprIdx> args_of(const Expr& e) const {
        const auto args = f_.args_of(e);
        return {args.begin(), args.end()};
    }

    Sym region_operand(ExprIdx a) {
        if (a == kNone) return {};
        const Value v = value(a);
        if (v.owns.empty()) return {};
        return region_of(v.owns[0]);
    }
    Sym region_of(const Own& o) const {
        return o.par ? Sym{Sym::Kind::Reg, o.index} : Sym{Sym::Kind::Loc, levels_[o.index]};
    }

    Value make(ExprIdx i) {
        const Expr e = f_.exprs[i];
        switch (e.op) {
        case Op::None: case Op::Unit: case Op::Int: case Op::Float: case Op::Bool: case Op::Text: case Op::Empty: return {};

        case Op::Local: case Op::Field: case Op::Part: case Op::CasePart: case Op::SomeValue: case Op::OkValue: case Op::ErrValue:
        case Op::Deref: case Op::Index: case Op::MapKey: case Op::MapValue: case Op::Copy: {
            const Place p = where(e.op == Op::Copy ? e.a : i);
            Value v;
            v.owns = p.held;
            v.via = p.held_via;
            return v;
        }
        case Op::Move: return move(e);

        //   | _, S, .view v x => match look S.s x with
        //     | some _ => some (setView S v (.var x))
        //     | none => none
        case Op::View: case Op::Inout: case Op::AsStr: case Op::AsSlice: {
            const Place p = where(e.a);
            Value v;
            v.owns = p.at;
            add_to(v.owns, p.held);
            v.via = p.via;
            return v;
        }

        case Op::Struct: case Op::Case: case Op::Tuple: case Op::Array: return together(values(args_of(e)));
        case Op::List: {
            const std::vector<ExprIdx> args = args_of(e);
            const std::vector<Value> all = values(args);
            Value v;
            v.in = region_operand(e.a);
            if (e.a != kNone) v.made = i;
            for (std::size_t n = 0; n < all.size(); ++n) store_in(all[n], args[n], v.in, e.span, e.a == kNone ? Span{} : f_.exprs[e.a].span);
            return v;
        }
        case Op::Some: case Op::Ok: case Op::Err: return value(e.a);
        case Op::OrElse: {
            const Place p = where(e.a);
            Value v = value(e.b);
            add_to(v.owns, p.held);
            v.via.clear();
            return v;
        }
        case Op::IsSome: case Op::IsOk: case Op::IsCase: where(e.a); return {};
        case Op::Cut: {
            const std::vector<Value> all = values({e.a, e.b, e.c});
            return all[0];
        }
        case Op::NextPiece: {
            const Place p = where(e.a);
            Value v;
            v.owns = p.held;
            v.via = p.held_via;
            set(e.index, std::move(v), e.span);
            return {};
        }
        case Op::Call: return call(e);
        case Op::Builtin: return builtin(i, e);
        case Op::Neg: case Op::BitNot: case Op::Not: case Op::Binary: case Op::TextCompare: case Op::Convert: case Op::And: case Op::Or:
        case Op::SliceLen: case Op::Show:
            values({e.a, e.b});
            return {};
        }
        return {};
    }

    //   | _, S, .move x y => match look S.s y with
    //     | some a => some (setVar (kill S y) x a)
    //     | none => none
    Value move(const Expr& e) {
        const Place p = where(e.a);
        Value v;
        v.in = regions_of(p.at);
        v.owns = p.held;
        v.via = p.held_via;
        if (!now_.reached || p.at.empty()) return v;
        const bool whole = p.at.size() == 1 && p.at[0].path.empty() && p.open && !p.at[0].par;
        for (const Own& o : p.at) {
            touches_.push_back({o, {}, e.span, true});
            kill(o, {}, {Why::Kind::Moved, e.span, o, 0});
        }
        if (whole) {
            const LocalIdx l = p.at[0].index;
            v.made = now_.vars[l].value.made;
            lose(l, {});
            now_.vars[l].holds.clear();
        }
        return v;
    }

    // ---- Storing ----

    //   | _, S, .append x y => match look S.s x, look S.s y with
    //     | some a, some b =>
    //       if x ≠ y ∧ outlivesAll b a = true then
    //         some (setVar (kill S y) x a)
    //       else none
    void store(const Value& v, ExprIdx what, const Owns& to, Span to_span) {
        if (!owns_memory(f_.exprs[what].type) || to.empty()) return;
        const Regions region = regions_of(to);
        const Own& o = to[0];
        store_in(v, what, region, to_span, now_.reached ? f_.locals[o.index].at : Span{});
    }
    void store_in(const Value& v, ExprIdx what, const Regions& to, Span container, Span container_made) {
        if (!now_.reached || !owns_memory(f_.exprs[what].type)) return;
        if (const Sym* bad = v.in.first_too_short(to); bad != nullptr) report_store(v, what, *bad, to.all()[0], container, container_made);
    }

    // ---- Calls ----

    // def sameDest (R : Rules) : List (List Sym) → Option (Option (List Sym))
    // def flowOk (R : Rules) (bs : List (List Sym)) : Option (List Sym) → Bool
    //   | d, S, .call f bys ins vws regs res => ...
    //           if (... && distinct (bys ++ ins) && os.all (ownerFree (bys ++ ins))
    //               && flowOk R bs dst && regs.all (usable nreg d)) = true then
    //             let K := afterSt S dst bys ins
    Value call(const Expr& e) {
        const FnDecl& callee = program_.functions[e.index];
        const std::vector<ExprIdx> args = args_of(e);
        const std::vector<Value> all = values(args);
        exclusive(args, all);

        std::optional<std::size_t> first; // the first `inout` argument
        Regions dest;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (!is_inout(f_.exprs[args[i]].type)) continue;
            const Regions r = regions_of(all[i].owns);
            if (!first) {
                first = i;
                dest = r;
            } else if (r != dest) {
                report_two(args[*first], dest, args[i], r);
            }
        }
        if (first)
            for (std::size_t i = 0; i < args.size(); ++i) {
                const Expr& a = f_.exprs[args[*first]];
                const Own* o = all[*first].owns.empty() ? nullptr : &all[*first].owns[0];
                store_in(all[i], args[i], dest, place_span(a), o == nullptr ? Span{} : f_.locals[o->index].at);
            }
        change_all(args, all, e.span);

        // def mapRet (d : Option (List Sym)) (bs : List (List Sym)) (regs : List Sym) : Sym → Option (List Sym)
        //   | .heap => some [.heap]
        //   | .dest => d
        //   | .arg i => bs[i]?
        //   | .reg i => (regs[i]?).map fun r => [r]
        // def mapRets (d : Option (List Sym)) (bs : List (List Sym)) (regs : List Sym) : List Sym → Option (List Sym)
        //   | s :: ss => match mapRet d bs regs s, mapRets d bs regs ss with
        //     | some a, some b => some (join a b)
        Value v;
        for (const std::uint32_t p : from_of(callee)) {
            if (is_region_ref(f_.exprs[args[p]].type)) {
                if (!all[p].owns.empty()) v.in.add(region_of(all[p].owns[0]));
            } else if (is_inout(f_.exprs[args[p]].type)) {
                v.in.add(regions_of(all[p].owns));
            } else {
                v.in.add(all[p].in);
            }
            //             | .view _ j => match vws[j]? with
            //               | some w => match look S.w w with
            //                 | some o => some (setView K res o)
            add_to(v.owns, all[p].owns);
            add_to(v.via, all[p].via);
        }
        return v;
    }

    // The parameters that a result may come from. Without `from` there can be only one possible answer:
    // - A result that looks at something comes from the only parameter that does so too.
    // - A result that owns memory comes from the only parameter that can give it some, when that one is passed by value.
    // This only fills in the signature. The model always has the parameter written down.
    std::vector<std::uint32_t> from_of(const FnDecl& f) const {
        if (!f.from.empty()) return f.from;
        const bool has_error = f.error != type::None;
        if (!program_.borrows(f.result) && !(has_error && program_.borrows(f.error))) {
            if (!owns_memory(f.result) && !(has_error && owns_memory(f.error))) return {};
            std::vector<std::uint32_t> gives;
            for (std::uint32_t i = 0; i < f.params.size(); ++i) {
                const TypeId t = f.params[i].type;
                if (is_region_ref(t) || owns_memory(is_inout(t) ? types_.arg(t) : t)) gives.push_back(i);
            }
            return gives.size() == 1 && types_.kind(f.params[gives[0]].type) != TypeKind::Inout ? gives : std::vector<std::uint32_t>{};
        }
        std::vector<std::uint32_t> looks;
        for (std::uint32_t i = 0; i < f.params.size(); ++i)
            if (program_.borrows(f.params[i].type) && !is_region_ref(f.params[i].type)) looks.push_back(i);
        return looks.size() == 1 ? looks : std::vector<std::uint32_t>{};
    }

    // Rule 3: nothing else in the call looks at what an `inout` argument can change.
    void exclusive(const std::vector<ExprIdx>& args, const std::vector<Value>& all) {
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (!is_inout(f_.exprs[args[i]].type)) continue;
            for (std::size_t j = 0; j < args.size(); ++j) {
                const bool twice = is_inout(f_.exprs[args[j]].type);
                if (j == i || (twice && j < i)) continue;
                for (const Own& o : all[i].owns)
                    if (looks_at(all[j].owns, o)) {
                        report_overlap(args[j], f_.exprs[args[i]].span, o, twice);
                        break;
                    }
            }
        }
    }
    void change_all(const std::vector<ExprIdx>& args, const std::vector<Value>& all, Span at) {
        for (std::size_t i = 0; i < args.size(); ++i)
            if (is_inout(f_.exprs[args[i]].type)) change(all[i].owns, all[i].via, at);
    }

    Value builtin(ExprIdx i, const Expr& e) {
        const auto b = static_cast<Builtin>(e.index);
        const std::vector<ExprIdx> args = args_of(e);
        const std::vector<Value> all = values(args);
        exclusive(args, all);
        const Value self = all.empty() ? Value{} : all[0];
        Value v;
        switch (b) {
        //   | d, S, .new x r => if usable nreg d r then some (setVar S x [r]) else none
        //   | d, S, .copy x y r => match look S.s y with
        //     | some _ => if usable nreg d r then some (setVar S x [r]) else none
        //     | none => none
        //   | d, S, .copyV x v r => match look S.w v with
        //     | some _ => if usable nreg d r then some (setVar S x [r]) else none
        //     | none => none
        // `usable` is a matter of names here: `using` can only name a region that is open or a parameter.
        case Builtin::New: case Builtin::WithCapacity: case Builtin::Copy:
            v.in = region_operand(e.a);
            if (e.a != kNone) v.made = i;
            return v;
        case Builtin::ListAppend: case Builtin::ListTryAppend: case Builtin::MapInsert: case Builtin::MapTryInsert: case Builtin::PoolInsert: case Builtin::SetInsert:
            for (std::size_t n = 1; n < args.size(); ++n) store(all[n], args[n], self.owns, place_span(f_.exprs[args[0]]));
            if (b != Builtin::SetInsert) v.in = regions_of(self.owns); // the old value of a key
            break;
        //   | _, S, .pop x y => match look S.s y with
        //     | some a => if x ≠ y then some (setVar (setVar S y a) x a) else none
        //     | none => none
        case Builtin::ListPop: case Builtin::MapRemove: case Builtin::PoolRemove: v.in = regions_of(self.owns); break;
        case Builtin::ListGet: case Builtin::MapGet: case Builtin::PoolGet: return self;
        case Builtin::MapGetMut: case Builtin::PoolGetMut: return self; // whoever uses the result changes something
        case Builtin::TextLines: case Builtin::TextSplit: case Builtin::TextTrim: case Builtin::TextAsStr: {
            v = together(all);
            v.in = {};
            return v;
        }
        //   | _, S, .resetP i =>
        //     if R.ownerReset then none
        case Builtin::RegionReset:
            if (self.owns.empty() || !now_.reached) return v;
            if (self.owns[0].par) report(msg("E0304", "lent"), e.span, {f_.locals[self.owns[0].index].name});
            else end_region(self.owns[0].index, e.span, true);
            return v;
        default: break;
        }
        change_all(args, all, e.span);
        return v;
    }

    // ---- The end of the function ----

    // def retOk (fn : Fn) (S : St) : Ret → Bool
    //   | .own x srcs => match look S.s x with
    //     | some a => outlivesAll a srcs && decide (x < fn.nby ∨ fn.nby + fn.nin ≤ x) &&
    //         srcs.all fun s => match s with | .loc _ => false | _ => true
    //     | none => false
    //   | .view v j => match look S.w v with
    //     | some o => decide (o = .par j)
    //     | none => false
    void returned(const Value& v, ExprIdx e) {
        if (!now_.reached) return;
        const std::vector<std::uint32_t> from = from_of(decl_);
        const auto named = [&](LocalIdx p) { return std::find(from.begin(), from.end(), p) != from.end(); };
        const Span at = value_span(e);
        Regions src;
        for (const std::uint32_t p : from) {
            if (is_region_param(p)) src.add(Sym{Sym::Kind::Reg, p});
            else if (f_.locals[p].is_inout) src.add(Sym{Sym::Kind::Dest, 0});
            else if (owns_memory(f_.locals[p].type)) src.add(Sym{Sym::Kind::Arg, p});
        }
        Locals missing;
        for (const Sym have : v.in.all()) {
            if (Regions(have).outlives_all(src)) continue;
            if (have.kind == Sym::Kind::Loc) {
                if (!final_) return;
                const LocalIdx r = open_[have.index];
                Diagnostic& d = report(msg("E0302", "result"), at, {f_.locals[r].name});
                d.note(0, f_.locals[r].at);
                copy_of(d, at);
                return;
            }
            LocalIdx p = have.index;
            if (have.kind == Sym::Kind::Dest)
                for (p = 0; p + 1 < decl_.params.size() && (!f_.locals[p].is_inout || is_region_param(p));) ++p;
            add_to(missing, p);
        }
        for (const Own& o : v.owns) {
            if (!o.par) return void(report(msg("E0304", "result"), at, {name(o)}));
            if (!named(o.index)) add_to(missing, o.index);
        }
        if (missing.empty() || !final_) return;
        if (missing_.empty()) missing_at_ = at;
        add_to(missing_, missing);
    }

    // def checkFn (R : Rules) (P : List Fn) (fn : Fn) : Bool :=
    //   match check R P fn.nreg 0 (startSt fn) fn.body with
    //   | some S => ((List.range fn.nin).all fun i => match look S.s (fn.nby + i) with
    //       | some a => outlivesAll a [.dest]
    //       | none => false) && retOk fn S fn.ret
    void leave_function(Span at) {
        for (LocalIdx i = 0; i < decl_.params.size(); ++i) {
            if (!f_.locals[i].is_inout || is_region_param(i)) continue;
            const Var& v = now_.vars[i];
            const Regions dest{Sym{Sym::Kind::Dest, 0}};
            if (v.usable && v.value.in.outlives_all(dest)) continue;
            if (!v.usable && v.why.kind == Why::Kind::Unset) continue;
            if (!final_) continue;
            const Sym* bad = v.value.in.first_too_short(dest);
            if (v.usable && bad != nullptr && bad->kind == Sym::Kind::Arg) {
                Diagnostic& d = report(msg("E0302", "caller"), v.set_at, {snippet(v.set_at), f_.locals[i].name});
                copy_of(d, v.set_at);
            } else {
                const bool differs = !v.usable && v.why.kind == Why::Kind::Regions;
                report(differs ? msg("E0302", "some") : msg("E0302", "left"), at, {f_.locals[i].name}).note(0, v.set_at);
            }
        }
    }

    // ---- Messages ----

    Diagnostic& report(const CodeInfo& info, Span at, std::vector<std::string> args) {
        const bool fresh = final_ && now_.reached && told_.emplace(info.code, info.variant, at.start).second;
        if (fresh) return diag_.report(info, at, std::move(args));
        nowhere_.emplace_back(info, at, std::move(args));
        return nowhere_.back();
    }

    std::string text_of(Span s) const { return std::string(sources_.file(s.file).text().substr(s.start, s.end - s.start)); }
    // Code as a name in a message.
    std::string snippet(Span s) const {
        std::string t = text_of(s);
        for (const std::string_view word : {"inout ", "view ", "try "})
            if (t.starts_with(word)) t.erase(0, word.size());
        if (const std::size_t line = t.find('\n'); line != std::string::npos) t = t.substr(0, line) + "...";
        if (t.size() > 40) t = t.substr(0, 37) + "...";
        return t;
    }
    std::string name(const Own& o) const { return name(o.index); }
    std::string name(LocalIdx l) const {
        const LocalVar& v = f_.locals[l];
        return v.hidden ? snippet(now_.vars[l].set_at.end != 0 ? now_.vars[l].set_at : v.at) : v.name;
    }
    Span place_span(const Expr& e) const {
        return e.op == Op::Inout || e.op == Op::View || e.op == Op::AsSlice ? f_.exprs[e.a].span : e.span;
    }
    // Without the `ok( )` around a result.
    Span value_span(ExprIdx e) const {
        while (f_.exprs[e].op == Op::Ok || f_.exprs[e].op == Op::Err || f_.exprs[e].op == Op::Some) e = f_.exprs[e].a;
        return f_.exprs[e].span;
    }
    std::string region_name(Sym s) const {
        if (s.kind == Sym::Kind::Loc) return f_.locals[open_[s.index]].name;
        return s.kind == Sym::Kind::Reg ? f_.locals[s.index].name : "";
    }
    Span region_span(Sym s) const { return f_.locals[s.kind == Sym::Kind::Loc ? open_[s.index] : s.index].at; }
    static bool has_name(Sym s) { return s.kind == Sym::Kind::Loc || s.kind == Sym::Kind::Reg; }

    // Adds `.copy()` to the code in `at`.
    void copy_of(Diagnostic& d, Span at) const {
        const std::string t = text_of(at);
        int depth = 0;
        bool parts = false, quoted = false;
        for (std::size_t i = 0; i < t.size(); ++i) {
            if (t[i] == '\\') ++i;
            else if (t[i] == '"') quoted = !quoted;
            else if (quoted) continue;
            else if (t[i] == '(' || t[i] == '[' || t[i] == '{') ++depth;
            else if (t[i] == ')' || t[i] == ']' || t[i] == '}') --depth;
            else if (t[i] == ' ' && depth == 0 && !(i == 4 && t.starts_with("view "))) parts = true;
        }
        if (parts) d.fix({at.file, at.start, at.start}, "(");
        d.fix({at.file, at.end, at.end}, parts ? ").copy()" : ".copy()");
    }
    bool copies(ExprIdx e) {
        const TypeId t = f_.exprs[e].type;
        return program_.copies(types_.kind(t) == TypeKind::View ? types_.arg(t) : t);
    }
    // The code after `using` when a value moves to region `to`. Empty when the code looks different than expected.
    std::optional<std::pair<Span, std::string>> other_region(ExprIdx made, Sym to) const {
        if (made == kNone) return std::nullopt;
        const Expr& e = f_.exprs[made];
        const Span r = f_.exprs[e.a].span;
        if (r.file != e.span.file || r.start < e.span.end) return std::nullopt;
        std::string between = text_of({r.file, e.span.end, r.start});
        std::erase(between, ' ');
        if (between != "using") return std::nullopt;
        if (has_name(to)) return std::pair{r, region_name(to)};
        return std::pair{Span{r.file, e.span.end, r.end}, std::string()};
    }

    void report_store(const Value& v, ExprIdx what, Sym bad, Sym to, Span container, Span container_made) {
        if (!final_) return;
        const Span at = f_.exprs[what].span;
        std::vector<std::string> args{snippet(at), snippet(container)};
        if (!has_name(bad)) {
            if (copies(what)) copy_of(report(msg("E0302", "caller"), at, args), at);
            else report(msg("E0302", "caller unique"), at, args);
            return;
        }
        args.push_back(region_name(to));
        args.push_back(region_name(bad));
        const auto fixed = other_region(v.made, to);
        const bool copy = !fixed && copies(what);
        const std::string where = has_name(to) ? " using " + region_name(to) : "";
        args.push_back((fixed ? text_of(f_.exprs[v.made].span) : "...") + where);
        Diagnostic& d = copy ? report(msg("E0302", "copy"), at, args) : report(msg("E0302"), at, args);
        if (has_name(to)) d.note(0, region_span(to));
        else if (container_made.end != 0 && to.kind == Sym::Kind::Heap) d.note(2, container_made);
        d.note(1, region_span(bad));
        if (fixed) {
            d.fix(fixed->first, fixed->second);
            if (to.kind == Sym::Kind::Loc && to.index > 0) d.has_other_choices(); // the regions around it live long enough too
        } else if (copy) copy_of(d, at);
    }

    void report_two(ExprIdx a, const Regions& ra, ExprIdx b, const Regions& rb) {
        if (!final_) return;
        const auto lives = [&](const Regions& r) {
            const Sym s = r.all()[0];
            if (has_name(s)) return "lives in region `" + region_name(s) + '`';
            if (s.kind == Sym::Kind::Heap) return std::string("is in no region");
            return std::string("comes from the caller");
        };
        const Span first = place_span(f_.exprs[a]), second = place_span(f_.exprs[b]);
        report(msg("E0302", "two"), second, {snippet(first), snippet(second), lives(ra), lives(rb)}).note(0, first).note(1, second);
    }

    void report_overlap(ExprIdx looks, Span changes, const Own& what, bool twice) {
        const Span at = f_.exprs[looks].span;
        const std::string n = name(what);
        if (twice) return void(report(msg("E0303", "twice"), at, {n}).note(0, changes));
        if (!copies(looks)) return void(report(msg("E0303"), at, {n}).note(0, changes));
        Diagnostic& d = report(msg("E0303", "copy"), at, {n});
        d.note(0, changes);
        copy_of(d, at);
    }

    void report_from(const Locals& missing, Span at) {
        const Ast& tree = program_.modules[decl_.module].ast;
        const NodeIdx sig = tree.child(decl_.node, 1), result = tree.child(sig, 3), from = tree.child(sig, 4), with = tree.child(sig, 5);
        std::string n;
        for (const LocalIdx p : missing) n += (n.empty() ? "" : ", ") + f_.locals[p].name;
        Diagnostic& d = report(msg("E0302", "from"), at, {f_.locals[missing[0]].name});
        if (from != kNoNode) {
            const Span s = tree.span(from);
            d.fix({s.file, s.end, s.end}, ", " + n);
        } else if (result != kNoNode) {
            const Span s = tree.span(result);
            d.fix({s.file, s.end, s.end}, " from " + n);
        } else {
            const Span s = tree.span(sig);
            const TypeId t = decl_.result;
            const std::string type = " -> " + type_name(program_, names_, t);
            const std::uint32_t end = with == kNoNode ? s.end : s.start;
            if (with == kNoNode) d.fix({s.file, end, end}, type + " from " + n);
        }
    }

    // The variable `l` is used, but what it needs is gone.
    void report_use(LocalIdx l, Span at, const Why& why) {
        const LocalVar& var = f_.locals[l];
        const Var& v = now_.vars[l];
        switch (why.kind) {
        case Why::Kind::Unset: return;
        case Why::Kind::Region: {
            Diagnostic& d = report(msg("E0302", "ended"), at, {name(l), f_.locals[why.region].name});
            d.note(0, f_.locals[why.region].at).note(1, v.set_at);
            if (levels_[why.region] == 0)
                if (const auto fixed = other_region(v.value.made, {})) d.fix(fixed->first, fixed->second);
            return;
        }
        case Why::Kind::Reset: {
            const Sym in = v.value.in.all()[0];
            report(msg("E0304", "reset"), why.at, {f_.locals[why.region].name, name(l), region_name(in)})
                .note(0, has_name(in) ? region_span(in) : var.at).note(1, at);
            return;
        }
        case Why::Kind::Regions: report(msg("E0302", "differ"), at, {name(l)}); return;
        case Why::Kind::Paths: report(msg("E0304", "paths"), at, {name(l)}); return;
        case Why::Kind::Changed: case Why::Kind::Moved: case Why::Kind::Ends: break;
        }
        const std::string owner = name(why.owner);
        const bool owner_hidden = !why.owner.par && f_.locals[why.owner.index].hidden;
        if (why.kind == Why::Kind::Ends) {
            if (owner_hidden) report(msg("E0304", "temporary"), v.set_at, {name(l)}).note(0, at);
            else report(msg("E0304", "ends"), why.at, {owner, name(l)}).note(0, v.set_at).note(1, at);
            return;
        }
        if (why.kind == Why::Kind::Moved) {
            Diagnostic& d = report(msg("E0304", "moved"), why.at, {owner, name(l)});
            d.note(0, v.set_at).note(1, at);
            copy_of(d, why.at);
            return;
        }
        const bool can_copy = v.set_at.end != 0 && owned_copies(var.type);
        if (var.hidden && (var.name == "items" || var.name == "map" || var.name == "pieces")) {
            const bool whole = var.name != "pieces" && types_.kind(var.type) == TypeKind::View && can_copy;
            Diagnostic& d = whole ? report(msg("E0304", "loop copy"), why.at, {owner}) : report(msg("E0304", "loop"), why.at, {owner});
            const Span over = loop_span(l, v.set_at);
            d.note(0, over);
            if (whole) copy_of(d, over);
            return;
        }
        const bool written = !var.hidden && can_copy && !in_loop_head(l);
        Diagnostic& d = written ? report(msg("E0304", "copy"), why.at, {owner, name(l)}) : report(msg("E0304"), why.at, {owner, name(l)});
        d.note(0, v.set_at).note(1, at);
        if (written) {
            // `let v = view xs[0]` becomes `let v = xs[0].copy()`. With a type, or in a `var` that may get another view
            // later, `view` has to stay.
            const Span s = v.set_at;
            if (plain_let(l) && text_of(s).starts_with("view ")) d.fix({s.file, s.start, s.start + 5}, "");
            copy_of(d, s);
        }
    }
    bool owned_copies(TypeId t) {
        if (t == type::Str) return true;
        if (types_.kind(t) != TypeKind::View) return false;
        const TypeId of = types_.arg(t);
        return types_.kind(of) != TypeKind::Slice ? program_.copies(of) : program_.copies(types_.arg(of));
    }
    // The hidden view of a loop is made from the code after `in`.
    Span loop_span(LocalIdx l, Span at) const {
        for (const Stmt& s : f_.stmts)
            if (s.kind == StmtKind::Init && s.local == l) return place_span(f_.exprs[s.a]);
        return at;
    }
    bool plain_let(LocalIdx l) const { // `let` without a type
        const Ast& tree = program_.modules[decl_.module].ast;
        const NodeIdx n = l < decl_.locals.size() ? decl_.locals[l].node : kNoNode;
        return n != kNoNode && tree.kind(n) == NodeKind::Let && tree.child(n, 1) == kNoNode;
    }
    // Names that a loop, a match or `let (a, b)` gives its parts.
    bool in_loop_head(LocalIdx l) const {
        const Ast& tree = program_.modules[decl_.module].ast;
        if (l >= decl_.locals.size()) return true;
        const NodeIdx n = decl_.locals[l].node;
        if (n == kNoNode || (tree.kind(n) != NodeKind::Let && tree.kind(n) != NodeKind::Var)) return true;
        return tree.children(tree.child(n, 0)).size() != 1;
    }

    Program& program_;
    TypeTable& types_;
    const SourceManager& sources_;
    const Interner& names_;
    Function& f_;
    const FnDecl& decl_;
    DiagnosticEngine& diag_;

    State now_;
    bool final_ = true;               // false while a loop is still being explored
    StmtIdx at_ = 0;                  // the statement that is being checked
    std::vector<std::uint32_t> levels_; // of the region blocks
    std::vector<LocalIdx> open_;        // the region blocks around this place
    std::vector<Touch> touches_;        // of this statement
    std::vector<Loop> loops_;
    std::map<std::uint32_t, std::vector<State>> leaves_;
    std::map<StmtIdx, std::set<LocalIdx>> early_drops_;
    std::set<std::tuple<std::string_view, std::string_view, std::uint32_t>> told_;
    Locals missing_; // parameters that belong after `from`
    Span missing_at_;
    std::deque<Diagnostic> nowhere_; // messages that nobody needs
};

} // namespace

void check_regions(Program& program, const SourceManager& sources, const Interner& names, std::vector<Function>& functions,
                   DiagnosticEngine& diag) {
    for (Function& f : functions)
        if (program.functions[f.decl].header == kNoIndex) Checker(program, sources, names, f, diag).run();
}

} // namespace gijk::verify
