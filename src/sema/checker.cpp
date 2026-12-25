#include "sema/checker.hpp"

#include "sema/exports.hpp"
#include "sema/literals.hpp"

#include <algorithm>
#include <iterator>
#include <set>
#include <utility>

namespace gijk {
namespace {

class Checker {
public:
    Checker(SourceManager& sources, Interner& names, DiagnosticEngine& diag, Program& program, Resolver& resolver)
        : sources_(sources), names_(names), diag_(diag), program_(program), types_(program.types), resolver_(resolver) {}

    void run(bool needs_main) {
        find_main(needs_main);
        // Functions with all types written down come first. Their calls decide the types of the others.
        for (std::uint32_t f = 0; f < program_.functions.size(); ++f)
            if (!program_.functions[f].infers_params) function(f);
        for (bool again = true; again;) {
            again = false;
            for (std::uint32_t f = 0; f < program_.functions.size(); ++f) {
                if (program_.functions[f].state != FnDecl::State::New || !program_.functions[f].was_called) continue;
                function(f);
                again = true;
            }
        }
        for (const FnDecl& f : program_.functions) {
            if (f.state != FnDecl::State::New) continue;
            for (const ParamDecl& p : f.params)
                if (p.inferred) {
                    diag_.report(msg("E0221"), program_.modules[f.module].ast.span(p.node), {text(p.name), text(f.name)});
                    break;
                }
        }
        for (const FnDecl& f : program_.functions) {
            if (!f.test || (f.params.empty() && f.type_params.empty() && (types_.shallow(f.result) == type::Void || f.result == type::Error))) continue;
            const Ast& tree = program_.modules[f.module].ast;
            diag_.report(msg("E0344"), tree.span(tree.child(signature_of(tree, f.node), 0)), {text(f.name)});
        }
        defaults();
        finish();
    }

private:
    // The type a value must have, and the code that asks for it.
    struct Want {
        TypeId type = type::None;
        Span from{};
    };

    struct Context {
        std::uint32_t module = 0;
        FnDecl* fn = nullptr;
        std::vector<std::uint32_t> scope;    // the locals that can be used
        std::set<std::uint32_t> narrowed;    // optional locals that are not `none` here
        unsigned loops = 0;
        bool returns_value = false;
    };

    enum class Later : std::uint8_t { Range, NegativeRange, Signed, Integer, Show, Copy, Known, Number, Order, Equal, MapKey, Memory };
    struct Check {
        Later what;
        std::uint32_t module;
        NodeIdx node;
        TypeId type;
    };

    // ---- Short names ----

    const Ast& ast() const { return program_.modules[cx_->module].ast; }
    NodeInfo& info(NodeIdx n) { return program_.modules[cx_->module].info[n]; }
    std::string text(SymId name) const { return std::string(names_.text(name)); }
    std::string source(NodeIdx n) const {
        const Span s = ast().span(n);
        return std::string(sources_.file(s.file).text().substr(s.start, s.end - s.start));
    }
    std::string name(TypeId t) const { return type_name(program_, names_, t); }
    TypeKind kind(TypeId t) const { return types_.kind(types_.shallow(t)); }
    // `view T` and `inout T` give T.
    TypeId base(TypeId t) const {
        t = types_.shallow(t);
        return kind(t) == TypeKind::View || kind(t) == TypeKind::Inout ? types_.shallow(types_.arg(t)) : t;
    }
    static bool is_text(TypeId t) { return t == type::Str || t == type::String; }
    bool is_open(TypeId t) const {
        t = types_.shallow(t);
        return types_.kind(t) == TypeKind::Var && types_.var_kind(t) == VarKind::Any;
    }
    bool is_numeric(TypeId t) const {
        t = types_.shallow(t);
        return is_number(t) || (types_.kind(t) == TypeKind::Var && types_.var_kind(t) != VarKind::Any);
    }
    NodeIdx peel(NodeIdx n) const {
        while (ast().kind(n) == NodeKind::Paren) n = ast().child(n, 0);
        return n;
    }
    bool is_none(NodeIdx n) const {
        n = peel(n);
        return ast().kind(n) == NodeKind::Literal && ast().op(n) == Tok::KwNone;
    }
    Span at(NodeIdx n) const { return ast().span(n); }
    static Span start_of(Span s) { return {s.file, s.start, s.start}; }
    static Span end_of(Span s) { return {s.file, s.end, s.end}; }
    Resolver::Place place() const { return {cx_->module, cx_->fn->type_params, cx_->fn->owner}; }
    void not_yet(NodeIdx n, std::string what) { diag_.report(msg("E0205"), at(n), {std::move(what)}); }
    void later(Later what, NodeIdx n, TypeId t) { checks_.push_back({what, cx_->module, n, t}); }
    std::uint32_t list(std::vector<TypeId> items) {
        if (items.empty()) return 0;
        program_.type_lists.push_back(std::move(items));
        return static_cast<std::uint32_t>(program_.type_lists.size() - 1);
    }

    // ---- Functions ----

    void find_main(bool needed) {
        const Module& m = program_.modules[0];
        const Declared* d = nullptr;
        for (const auto& [n, declared] : m.names)
            if (names_.text(n) == "main" && declared.kind == RefKind::Function) d = &declared;
        if (d == nullptr) {
            if (needed) diag_.report(msg("E0272"), {m.file, 0, 0});
            return;
        }
        const FnDecl& f = program_.functions[d->index];
        if (needed && !f.pub) diag_.report(msg("E0273"), d->at).fix(start_of(m.ast.span(f.node)), "pub ");
        if (!f.params.empty() || !f.type_params.empty() || (f.result != type::Void && !f.infers_result && f.result != type::Error))
            diag_.report(msg("E0274"), d->at);
        program_.main = d->index;
    }

    // Does the code hold a `return` with a value? Closures are not looked into.
    bool returns_value(const Ast& tree, NodeIdx n) const {
        if (tree.kind(n) == NodeKind::Closure) return false;
        if (tree.kind(n) == NodeKind::Return && tree.child(n, 0) != kNoNode) return true;
        for (const NodeIdx c : tree.children(n))
            if (returns_value(tree, c)) return true;
        return false;
    }

    void function(std::uint32_t index) {
        FnDecl& f = program_.functions[index];
        if (f.state != FnDecl::State::New) return;
        f.state = FnDecl::State::Busy;
        Context cx;
        cx.module = f.module;
        cx.fn = &f;
        Context* const outer = std::exchange(cx_, &cx);
        for (const ParamDecl& p : f.params) {
            const NodeIdx t = ast().child(p.node, 1);
            const std::uint32_t l = declare(ast().child(p.node, 0), p.type, p.node, p.inferred ? p.decided_at : at(t == kNoNode ? p.node : t));
            f.locals[l].is_param = true;
        }
        const NodeIdx body = ast().child(f.node, 2);
        if (f.infers_result && !returns_value(ast(), body)) types_.unify(f.result, type::Void, at(f.node));
        const bool falls = block(body);
        const TypeId result = types_.shallow(f.result);
        if (falls && result != type::Void && result != type::Error) {
            const NodeIdx sig = ast().child(f.node, 1);
            Diagnostic& d = diag_.report(msg("E0249"), at(ast().child(sig, 0)), {name(result)});
            if (ast().child(sig, 3) != kNoNode) d.note(0, at(ast().child(sig, 3)));
        }
        f.state = FnDecl::State::Done;
        cx_ = outer;
    }

    // ---- Locals ----

    std::uint32_t declare(NodeIdx name_node, TypeId t, NodeIdx node, Span origin, bool changes = false) {
        const SymId n = ast().name(name_node);
        Local l;
        l.name = n;
        l.type = t;
        l.at = at(name_node);
        l.origin = origin;
        l.node = node;
        l.changes = changes;
        const auto index = static_cast<std::uint32_t>(cx_->fn->locals.size());
        if (names_.text(n) != "_") {
            for (const std::uint32_t old : cx_->scope)
                if (cx_->fn->locals[old].name == n)
                    diag_.report(msg("E0204"), at(name_node), {text(n)}).note(0, cx_->fn->locals[old].at);
            cx_->scope.push_back(index);
        }
        cx_->fn->locals.push_back(l);
        info(name_node).ref = RefKind::Local;
        info(name_node).index = index;
        info(name_node).type = t;
        return index;
    }

    std::uint32_t find_local(SymId n) const {
        for (std::size_t i = cx_->scope.size(); i-- > 0;)
            if (cx_->fn->locals[cx_->scope[i]].name == n) return cx_->scope[i];
        return kNoIndex;
    }

    // Declares one name, or takes a tuple apart.
    void declare_names(NodeIdx names, TypeId t, NodeIdx node, Span origin, bool changes = false) {
        const auto all = ast().children(names);
        t = types_.shallow(t);
        if (all.size() == 1) {
            declare(all[0], t, node, origin, changes);
            return;
        }
        const TypeId tuple = base(t);
        const bool fine = kind(tuple) == TypeKind::Tuple && types_.args(tuple).size() == all.size();
        if (!fine && tuple != type::Error) {
            const std::size_t count = kind(tuple) == TypeKind::Tuple ? types_.args(tuple).size() : 1;
            diag_.report(msg("E0278"), at(names), {name(t), std::to_string(count), std::to_string(all.size())});
        }
        for (std::size_t i = 0; i < all.size(); ++i) {
            TypeId item = type::Error;
            if (fine) item = tuple == t ? types_.arg(tuple, i) : types_.view(types_.arg(tuple, i));
            declare(all[i], item, node, origin, changes);
        }
    }

    // ---- What is known about optional values ----

    // Adds the locals that are not `none` when the condition is `truth`.
    void facts(NodeIdx n, bool truth, std::set<std::uint32_t>& out) {
        n = peel(n);
        if (ast().kind(n) == NodeKind::Unary && ast().op(n) == Tok::KwNot) return facts(ast().child(n, 0), !truth, out);
        if (ast().kind(n) != NodeKind::Binary) return;
        const NodeIdx l = ast().child(n, 0), r = ast().child(n, 1);
        const Tok op = ast().op(n);
        if (op == (truth ? Tok::KwAnd : Tok::KwOr)) {
            facts(l, truth, out);
            facts(r, truth, out);
        } else if (op == (truth ? Tok::BangEqual : Tok::EqualEqual) && is_none(l) != is_none(r)) {
            const NodeIdx value = peel(is_none(l) ? r : l);
            if (ast().kind(value) == NodeKind::Name && info(value).ref == RefKind::Local) out.insert(info(value).index);
        }
    }

    static std::set<std::uint32_t> common(const std::set<std::uint32_t>& a, const std::set<std::uint32_t>& b) {
        std::set<std::uint32_t> out;
        std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::inserter(out, out.end()));
        return out;
    }

    // Forgets what is known about every variable that a loop body may change.
    void forget_changed(NodeIdx n) {
        const NodeKind k = ast().kind(n);
        const auto forget = [&](NodeIdx target, auto&& self) -> void {
            target = peel(target);
            if (ast().kind(target) == NodeKind::Tuple)
                for (const NodeIdx t : ast().children(target)) self(t, self);
            if (ast().kind(target) == NodeKind::Name) cx_->narrowed.erase(find_local(ast().name(target)));
        };
        if (k == NodeKind::Assign) forget(ast().child(n, 0), forget);
        for (const NodeIdx c : ast().children(n)) forget_changed(c);
    }

    // ---- Statements. Each gives true when the code after it can be reached. ----

    bool block(NodeIdx n) {
        const std::size_t visible = cx_->scope.size();
        bool falls = true;
        for (const NodeIdx s : ast().children(n)) falls = statement(s) && falls;
        cx_->scope.resize(visible);
        return falls;
    }

    bool statement(NodeIdx n) {
        switch (ast().kind(n)) {
        case NodeKind::Let: case NodeKind::Var: let(n); return true;
        case NodeKind::Assign: assign(n); return true;
        case NodeKind::If: return if_statement(n);
        case NodeKind::While: return while_loop(n);
        case NodeKind::For: for_loop(n); return true;
        case NodeKind::Match: {
            info(n).type = match(n, true, nullptr);
            return info(n).type != type::Never;
        }
        case NodeKind::Region: {
            const std::size_t visible = cx_->scope.size();
            declare(ast().child(n, 0), type::Region, n, at(n), true);
            const bool falls = block(ast().child(n, 1));
            cx_->scope.resize(visible);
            return falls;
        }
        case NodeKind::Parallel: case NodeKind::ParallelFor: not_yet(n, "parallel"); return true;
        case NodeKind::Return: return_statement(n); return false;
        case NodeKind::Break: case NodeKind::Continue:
            if (cx_->loops == 0) diag_.report(msg("E0252"), at(n), {source(n)});
            return false;
        default: {
            const TypeId t = expr(n);
            switch (ast().kind(peel(n))) {
            case NodeKind::Call: case NodeKind::Catch: case NodeKind::Coalesce: case NodeKind::Match: break;
            case NodeKind::Unary:
                if (ast().op(peel(n)) == Tok::KwTry) break;
                [[fallthrough]];
            default:
                if (t != type::Error) diag_.report(msg("E0253"), at(n));
            }
            return true;
        }
        }
    }

    void let(NodeIdx n) {
        const NodeIdx names = ast().child(n, 0), written = ast().child(n, 1), value = ast().child(n, 2);
        const bool changes = ast().kind(n) == NodeKind::Var;
        TypeId t = type::Error;
        Span origin = at(n);
        if (written != kNoNode) {
            t = sized(resolver_.type_of(place(), written), written);
            origin = at(written);
            if (value != kNoNode) {
                const Want w{t, origin};
                expr(value, &w);
            }
        } else if (value != kNoNode) {
            origin = at(value);
            t = expr(value);
            types_.seal(t);
            if (t == type::Void) {
                diag_.report(msg("E0280"), at(value));
                t = type::Error;
            }
        } else {
            diag_.report(msg("E0281"), at(names), {source(names)});
        }
        const std::size_t first = cx_->fn->locals.size();
        declare_names(names, t, n, origin, changes);
        if (value == kNoNode)
            for (std::size_t i = first; i < cx_->fn->locals.size(); ++i) cx_->fn->locals[i].starts_empty = true;
    }

    TypeId sized(TypeId t, NodeIdx written) {
        if (kind(t) != TypeKind::Slice) return t;
        diag_.report(msg("E0266"), at(written), {name(t)}).fix(start_of(at(written)), "view ");
        return type::Error;
    }

    // The type of the place that is changed, or Error after a report.
    TypeId target(NodeIdx n, bool whole) {
        const NodeIdx p = peel(n);
        TypeId t = type::Error;
        switch (ast().kind(p)) {
        case NodeKind::Name: {
            const std::uint32_t l = find_local(ast().name(p));
            if (l == kNoIndex || !whole) {
                t = expr(p);
                break;
            }
            Local& local = cx_->fn->locals[l];
            t = local.type;
            info(p).ref = RefKind::Local;
            info(p).index = l;
            cx_->narrowed.erase(l);
            if (kind(t) != TypeKind::Inout && local.starts_empty && !local.changes) {
                info(p).type = t; // the first value of a `let x: T`; moves are checked later
                return t;
            }
            break;
        }
        case NodeKind::Member: case NodeKind::Index: t = expr(p); break;
        default:
            expr(p);
            diag_.report(msg("E0246"), at(n));
            return type::Error;
        }
        t = types_.shallow(t);
        info(p).type = t;
        if (t == type::Error) return t;
        if (!changeable(p)) return type::Error;
        if (kind(t) == TypeKind::Inout) t = types_.shallow(types_.arg(t));
        if (n != p) info(n).type = t;
        return t;
    }

    void assign(NodeIdx n) {
        const NodeIdx left = ast().child(n, 0), right = ast().child(n, 1);
        const Tok op = ast().op(n);
        if (op == Tok::Equal && ast().kind(left) == NodeKind::Tuple) {
            const TypeId t = expr(right);
            const auto parts = ast().children(left);
            if (kind(t) != TypeKind::Tuple || types_.args(t).size() != parts.size()) {
                if (t != type::Error)
                    diag_.report(msg("E0278"), at(left),
                                 {name(t), std::to_string(kind(t) == TypeKind::Tuple ? types_.args(t).size() : 1),
                                  std::to_string(parts.size())});
                return;
            }
            for (std::size_t i = 0; i < parts.size(); ++i) {
                const TypeId want = target(parts[i], true);
                const TypeId have = types_.arg(t, i);
                if (want != type::Error && !types_.unify(want, have, at(right)))
                    diag_.report(msg("E0210"), at(parts[i]), {name(have), name(want)}).note(0, at(right));
            }
            return;
        }
        if (op == Tok::Equal) {
            // The value comes first: it may still use what is known about the old one.
            const NodeIdx p = peel(left);
            TypeId hint = type::None;
            Span from{};
            if (ast().kind(p) == NodeKind::Name) {
                if (const std::uint32_t l = find_local(ast().name(p)); l != kNoIndex) {
                    hint = cx_->fn->locals[l].type;
                    if (kind(hint) == TypeKind::Inout) hint = types_.arg(types_.shallow(hint));
                    from = cx_->fn->locals[l].origin;
                }
            }
            if (hint != type::None) {
                const Want w{hint, from};
                expr(right, &w);
                target(left, true);
            } else {
                const TypeId t = target(left, true);
                const Want w{t, at(left)};
                expr(right, t == type::Error ? nullptr : &w);
            }
            return;
        }
        const TypeId t = target(left, false);
        if (t == type::Error) {
            expr(right);
            return;
        }
        if (!is_numeric(t)) {
            expr(right);
            if (is_text(t)) diag_.report(msg("E0231"), at(n));
            else diag_.report(msg("E0230"), at(n), {std::string(operator_text(op)), name(t)});
            return;
        }
        if (is_bit_operator(op)) later(Later::Integer, n, t);
        const Want w{t, at(left)};
        expr(right, &w);
    }

    static bool is_bit_operator(Tok op) {
        switch (op) {
        case Tok::Amp: case Tok::Pipe: case Tok::Caret: case Tok::ShiftLeft: case Tok::ShiftRight:
        case Tok::PlusWrap: case Tok::MinusWrap: case Tok::StarWrap:
        case Tok::AmpEqual: case Tok::PipeEqual: case Tok::CaretEqual: case Tok::ShiftLeftEqual: case Tok::ShiftRightEqual:
        case Tok::PlusWrapEqual: case Tok::MinusWrapEqual: case Tok::StarWrapEqual:
            return true;
        default: return false;
        }
    }

    void condition(NodeIdx n) {
        const TypeId t = expr(n);
        if (base(t) == type::Bool) {
            info(n).want = type::Bool;
            return;
        }
        if (t == type::Error || t == type::Never) return;
        std::string example = "x != 0";
        if (kind(t) == TypeKind::Optional) example = source(n) + " != none";
        else if (is_numeric(base(t))) example = source(n) + " != 0";
        else if (has_length(base(t))) example = source(n) + ".len > 0";
        diag_.report(msg("E0232"), at(n), {name(t), example});
    }

    bool if_statement(NodeIdx n) {
        const NodeIdx test = ast().child(n, 0), no = ast().child(n, 2);
        condition(test);
        const std::set<std::uint32_t> before = cx_->narrowed;
        facts(test, true, cx_->narrowed);
        const bool yes_falls = block(ast().child(n, 1));
        std::set<std::uint32_t> after_yes = std::exchange(cx_->narrowed, before);
        facts(test, false, cx_->narrowed);
        bool no_falls = true;
        if (no != kNoNode) no_falls = ast().kind(no) == NodeKind::If ? if_statement(no) : block(no);
        if (yes_falls) cx_->narrowed = no_falls ? common(after_yes, cx_->narrowed) : after_yes;
        return yes_falls || no_falls;
    }

    bool has_break(NodeIdx n) const {
        const NodeKind k = ast().kind(n);
        if (k == NodeKind::Break) return true;
        if (k == NodeKind::While || k == NodeKind::For || k == NodeKind::Closure) return false;
        for (const NodeIdx c : ast().children(n))
            if (has_break(c)) return true;
        return false;
    }

    bool while_loop(NodeIdx n) {
        const NodeIdx test = ast().child(n, 0), body = ast().child(n, 1);
        forget_changed(body);
        condition(test);
        const std::set<std::uint32_t> before = cx_->narrowed;
        facts(test, true, cx_->narrowed);
        ++cx_->loops;
        block(body);
        --cx_->loops;
        cx_->narrowed = before;
        const bool breaks = has_break(body);
        if (!breaks) facts(test, false, cx_->narrowed);
        const NodeIdx t = peel(test);
        return breaks || ast().kind(t) != NodeKind::Literal || ast().op(t) != Tok::KwTrue;
    }

    void for_loop(NodeIdx n) {
        const NodeIdx names = ast().child(n, 0), over = ast().child(n, 1), body = ast().child(n, 2);
        const NodeIdx value = peel(over);
        TypeId item = type::Error;
        if (ast().kind(value) == NodeKind::Range) {
            item = range(value, type::None);
            info(value).type = info(over).type = types_.make(TypeKind::Range, {item});
        } else {
            const TypeId t = expr(over);
            const TypeId b = base(t);
            const bool changes = kind(t) == TypeKind::Inout && ast().kind(value) == NodeKind::Unary;
            const auto one = [&](TypeId of) { return changes ? types_.make(TypeKind::Inout, {of}) : types_.view(of); };
            switch (kind(b)) {
            case TypeKind::List: case TypeKind::Slice: case TypeKind::Array: item = one(types_.arg(b)); break;
            case TypeKind::Pieces: item = type::Str; break;
            case TypeKind::Map: {
                if (program_.is_set(b)) {
                    item = types_.view(types_.arg(b, 0));
                    break;
                }
                const TypeId k = types_.view(types_.arg(b, 0)), v = one(types_.arg(b, 1));
                item = types_.make(TypeKind::Tuple, {k, v});
                break;
            }
            case TypeKind::Error: break;
            default:
                if (is_numeric(b)) diag_.report(msg("E0259"), at(over), {name(t), "0.." + source(over)});
                else if (is_text(b)) diag_.report(msg("E0259"), at(over), {name(t), source(over) + ".lines()"});
                else diag_.report(msg("E0258"), at(over), {name(t)});
            }
        }
        forget_changed(body);
        const std::set<std::uint32_t> before = cx_->narrowed;
        const std::size_t visible = cx_->scope.size();
        if (kind(item) == TypeKind::Tuple && ast().children(names).size() == 1 && kind(base(info(over).type)) == TypeKind::Map &&
            !program_.is_set(base(info(over).type))) {
            diag_.report(msg("E0292"), at(names), {source(names)});
            item = type::Error;
        }
        declare_names(names, item, n, at(over));
        ++cx_->loops;
        block(body);
        --cx_->loops;
        cx_->scope.resize(visible);
        cx_->narrowed = before;
    }

    // The type of both ends.
    TypeId range(NodeIdx n, TypeId wanted) {
        const NodeIdx from = ast().child(n, 0), to = ast().child(n, 1);
        TypeId t = wanted == type::None ? types_.new_var(VarKind::Integer) : wanted;
        for (const NodeIdx end : {from, to}) {
            if (end == kNoNode) continue;
            const TypeId have = expr(end);
            const Want w{t, wanted != type::None || end == from || from == kNoNode ? Span{} : at(from)};
            if (!is_numeric(base(have)) && have != type::Error && wanted == type::None) {
                diag_.report(msg("E0210"), at(end), {"i64", name(have)});
                t = type::Error;
                continue;
            }
            coerce(end, have, w);
        }
        return types_.shallow(t);
    }

    void return_statement(NodeIdx n) {
        const NodeIdx value = ast().child(n, 0);
        FnDecl& f = *cx_->fn;
        const NodeIdx sig = ast().child(f.node, 1), written = ast().child(sig, 3);
        const TypeId result = types_.shallow(f.result);
        const Span from = written == kNoNode ? Span{} : at(written);
        if (value == kNoNode) {
            if (f.infers_result && is_open(result)) types_.unify(result, type::Void, at(n));
            else if (result != type::Void && result != type::Error) {
                Diagnostic& d = diag_.report(msg("E0251"), at(n), {name(result)});
                if (written != kNoNode) d.note(0, from);
            }
            return;
        }
        const TypeId t = raw(value, result == type::Void ? f.error : result);
        const TypeId have = no_failure(value, t);
        if (f.error != type::None && have != type::Error && same_declaration(have, f.error) && !same_declaration(have, result)) {
            info(n).index = 1; // returns the error
            coerce(value, have, {f.error, from});
            return;
        }
        if (f.error != type::None && becomes_error(have, f.error) && is_error_type(have) && !same_declaration(have, inner(result))) {
            info(n).index = 2; // returns an `Error` with the text of this one
            later(Later::Show, value, have);
            return;
        }
        if (have == type::Never) return;
        if (result == type::Void) {
            if (have == type::Void || have == type::Error) return;
            Diagnostic& d = diag_.report(msg("E0250"), at(value), {name(have)});
            if (written != kNoNode) d.note(0, from);
            return;
        }
        if (f.infers_result) {
            types_.seal(have);
            coerce(value, have, {result, types_.has_vars(f.result) ? types_.bound_at(f.result) : Span{}});
            return;
        }
        coerce(value, have, {result, from});
    }

    // `Error` of the standard library takes in every other error, as text. Never the other way round.
    bool becomes_error(TypeId have, TypeId want) const {
        have = types_.shallow(have);
        return program_.is_general_error(types_.shallow(want)) && !program_.is_general_error(have) &&
               (kind(have) == TypeKind::Struct || kind(have) == TypeKind::Enum);
    }
    // Some function names it after `!`.
    bool is_error_type(TypeId t) const {
        for (const FnDecl& f : program_.functions)
            if (f.error != type::None && same_declaration(f.error, t)) return true;
        return false;
    }
    TypeId inner(TypeId t) const { return kind(t) == TypeKind::Optional ? types_.shallow(types_.arg(t)) : t; }

    bool same_declaration(TypeId a, TypeId b) const {
        a = types_.shallow(a);
        b = types_.shallow(b);
        return a == b || (kind(a) == kind(b) && (kind(a) == TypeKind::Enum || kind(a) == TypeKind::Struct) &&
                          types_.data(a) == types_.data(b));
    }

    // ---- Values ----

    // The type of a value. With `want`, the value must fit it, and the result is that type.
    TypeId expr(NodeIdx n, const Want* want = nullptr) {
        const TypeId t = no_failure(n, raw(n, want == nullptr ? type::None : want->type));
        return want == nullptr ? t : coerce(n, t, *want);
    }

    // `hint` is the type the context would like. It decides only what is open, such as `none` or `[]`.
    TypeId raw(NodeIdx n, TypeId hint) {
        const TypeId t = types_.shallow(infer(n, types_.shallow(hint)));
        info(n).type = t;
        return t;
    }

    TypeId no_failure(NodeIdx n, TypeId t) {
        if (kind(t) != TypeKind::Result) return t;
        diag_.report(msg("E0214"), at(n), {name(types_.arg(t, 1))}).fix(start_of(at(n)), "try ");
        return info(n).type = type::Error;
    }

    // Can a value of type `have` be used as `want`? Fills in types that are not known yet.
    bool fits_type(TypeId have, TypeId want, Span where) {
        have = types_.shallow(have);
        want = types_.shallow(want);
        const TypeKind h = kind(have);
        if (h == TypeKind::Never || h == TypeKind::Error || want == type::Error) return true;
        const auto slice = [&](TypeId from, TypeId to) { // List<T> or [T; N] as [T]
            const TypeKind k = kind(from);
            if (kind(to) != TypeKind::Slice || (k != TypeKind::List && k != TypeKind::Array)) return types_.unify(from, to, where);
            return types_.unify(types_.arg(from), types_.arg(to), where);
        };
        switch (kind(want)) {
        case TypeKind::Var: return types_.unify(have, want, where);
        case TypeKind::Optional:
            if (h == TypeKind::Optional) return types_.unify(have, want, where);
            return fits_type(have, types_.arg(want), where);
        case TypeKind::Str: return is_text(base(have)) || (h == TypeKind::Var && types_.unify(have, want, where));
        case TypeKind::View: return slice(base(have), types_.shallow(types_.arg(want)));
        case TypeKind::Inout: return h == TypeKind::Inout && slice(base(have), types_.shallow(types_.arg(want)));
        default:
            if (h == TypeKind::View || h == TypeKind::Inout)
                return types_.unify(base(have), want, where) && program_.is_copy(want);
            return types_.unify(have, want, where);
        }
    }

    TypeId coerce(NodeIdx n, TypeId have, const Want& want) {
        info(n).want = want.type;
        if (!fits_type(have, want.type, want.from.end != 0 ? want.from : at(n))) {
            mismatch(n, have, want);
            info(n).want = type::Error;
            return type::Error;
        }
        return types_.shallow(want.type);
    }

    void mismatch(NodeIdx n, TypeId have, const Want& w) {
        const TypeId want = types_.shallow(w.type);
        const std::string wanted = name(want), got = name(have);
        const auto explain = [&](Diagnostic& d) -> Diagnostic& {
            if (w.from.end != 0) d.note(0, w.from);
            const NodeIdx p = peel(n);
            if (ast().kind(p) == NodeKind::Name && info(p).ref == RefKind::Local) {
                const Local& l = cx_->fn->locals[info(p).index];
                if (!(l.origin == w.from) && !l.is_param) d.note(1, l.origin);
            }
            return d;
        };
        if (kind(want) == TypeKind::Inout) {
            if (kind(have) != TypeKind::Inout && types_.unify(base(have), base(want), at(n))) {
                explain(diag_.report(msg("E0247"), at(n), {name(base(want))})).fix(start_of(at(n)), "inout ");
                return;
            }
        } else if (is_numeric(want) && is_numeric(base(have))) {
            Diagnostic& d = explain(diag_.report(msg("E0211"), at(n), {wanted, got}));
            d.fix(start_of(at(n)), wanted + '(').fix(end_of(at(n)), ")");
            return;
        } else if (kind(have) == TypeKind::Optional && kind(want) != TypeKind::Optional && fits_type(types_.arg(have), want, at(n))) {
            explain(diag_.report(msg("E0212"), at(n), {wanted, got, source(n)}));
            return;
        } else if ((want == type::String && have == type::Str) || (base(have) != have && base(have) == want)) {
            explain(diag_.report(msg("E0213"), at(n), {wanted, got})).fix(end_of(at(n)), ".copy()");
            return;
        }
        explain(diag_.report(msg("E0210"), at(n), {wanted, got}));
    }

    // A number, a truth value or a text behind a view counts as the value itself.
    TypeId operand(NodeIdx n, TypeId hint) {
        const TypeId t = no_failure(n, raw(n, hint));
        const TypeId b = base(t);
        if (b != t && program_.is_copy(b)) info(n).want = b;
        if (is_text(b)) info(n).want = type::Str;
        return b;
    }

    TypeId infer(NodeIdx n, TypeId hint) {
        const NodeKind k = ast().kind(n);
        // `?T` accepts a T, so a T is what a value may look at.
        if (kind(hint) == TypeKind::Optional && k != NodeKind::Literal && k != NodeKind::Paren && k != NodeKind::Match)
            hint = types_.shallow(types_.arg(hint));
        switch (k) {
        case NodeKind::Paren: return no_failure(ast().child(n, 0), raw(ast().child(n, 0), hint));
        case NodeKind::Name: return use_name(n);
        case NodeKind::Number: return number(n, hint, false);
        case NodeKind::Literal:
            if (ast().op(n) != Tok::KwNone) return type::Bool;
            return kind(hint) == TypeKind::Optional ? hint : types_.make(TypeKind::Optional, {types_.new_var(VarKind::Any)});
        case NodeKind::RawText:
            return hint == type::String || is_open(hint) ? type::String : type::Str;
        case NodeKind::Text: return interpolated(n, hint);
        case NodeKind::Tuple: {
            std::vector<TypeId> items;
            const auto parts = ast().children(n);
            for (std::size_t i = 0; i < parts.size(); ++i) {
                const bool known = kind(hint) == TypeKind::Tuple && types_.args(hint).size() == parts.size();
                if (known) {
                    const Want w{types_.arg(hint, i), {}};
                    items.push_back(expr(parts[i], &w));
                } else if (is_open(hint)) { // it will be stored, so a text in it owns its memory
                    const Want w{types_.new_var(VarKind::Any), {}};
                    items.push_back(expr(parts[i], &w));
                } else {
                    items.push_back(expr(parts[i]));
                }
            }
            return types_.make(TypeKind::Tuple, 0, items);
        }
        case NodeKind::NamedArg:
            expr(ast().child(n, 1));
            diag_.report(msg("E0224"), at(ast().child(n, 0)), {source(ast().child(n, 0))});
            return type::Error;
        case NodeKind::Array: return array(n, hint);
        case NodeKind::Range: diag_.report(msg("E0289"), at(n)); return type::Error;
        case NodeKind::Unary: return unary(n, hint);
        case NodeKind::Binary: return binary(n, hint);
        case NodeKind::Coalesce: return coalesce(n, hint);
        case NodeKind::Catch: return catch_error(n, hint);
        case NodeKind::Match: {
            const Want w{hint, {}};
            return match(n, false, hint == type::None ? nullptr : &w);
        }
        case NodeKind::Call: return call(n, hint);
        case NodeKind::Member: return member(n);
        case NodeKind::Index: return index(n);
        case NodeKind::StructValue: return struct_value(n, hint);
        case NodeKind::Using: return using_region(n, hint);
        case NodeKind::Generic:
            if (Resolver::is_later_type(source(ast().child(n, 0)))) not_yet(ast().child(n, 0), std::string(source(ast().child(n, 0))));
            else diag_.report(msg("E0269"), at(n), {source(n)});
            return type::Error;
        case NodeKind::Closure: not_yet(n, "a function without a name"); return type::Error;
        default: return type::Error;
        }
    }

    TypeId use_name(NodeIdx n) {
        const SymId word = ast().name(n);
        if (const std::uint32_t l = find_local(word); l != kNoIndex) {
            NodeInfo& i = info(n);
            i.ref = RefKind::Local;
            i.index = l;
            const TypeId t = types_.shallow(cx_->fn->locals[l].type);
            i.narrowed = kind(t) == TypeKind::Optional && cx_->narrowed.contains(l);
            return i.narrowed ? types_.arg(t) : t;
        }
        const Declared* d = resolver_.find(cx_->module, word);
        if (d == nullptr && (resolver_.named_type(place(), std::span(&n, 1), kNoNode, true) != type::None || word_is(word, "print") ||
                             word_is(word, "format"))) {
            diag_.report(msg("E0269"), at(n), {text(word)});
            return type::Error;
        }
        if (d == nullptr) {
            std::vector<SymId> locals;
            for (const std::uint32_t l : cx_->scope) locals.push_back(cx_->fn->locals[l].name);
            resolver_.unknown_name(cx_->module, word, at(n), locals, false);
            return type::Error;
        }
        return use_declared(n, *d, text(word));
    }

    bool word_is(SymId word, std::string_view what) const { return names_.text(word) == what; }

    TypeId use_declared(NodeIdx n, const Declared& d, const std::string& word) {
        if (d.kind == RefKind::Const) {
            info(n).ref = RefKind::Const;
            info(n).index = d.index;
            return program_.consts[d.index].type;
        }
        if (d.kind == RefKind::Function) diag_.report(msg("E0228"), at(n), {word}).fix(end_of(at(n)), "()");
        else diag_.report(msg("E0269"), at(n), {word});
        return type::Error;
    }

    TypeId number(NodeIdx n, TypeId hint, bool negative) {
        const ConstValue v = number_value(source(n), at(n), diag_);
        TypeId t;
        if (v.kind == ConstValue::Kind::Float) {
            t = is_float(hint) ? hint : types_.new_var(VarKind::Float);
        } else {
            t = is_number(hint) ? hint : types_.new_var(VarKind::Number);
            later(negative ? Later::NegativeRange : Later::Range, n, t);
        }
        return t;
    }

    TypeId interpolated(NodeIdx n, TypeId hint) {
        const auto parts = ast().children(n);
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (i % 2 == 0) {
                text_value(source(parts[i]), false, at(parts[i]), diag_);
                continue;
            }
            const TypeId t = expr(parts[i]);
            if (t == type::Void) diag_.report(msg("E0280"), at(parts[i]));
            else later(Later::Show, parts[i], t);
        }
        if (parts.size() > 1) return type::String;
        return hint == type::String || is_open(hint) ? type::String : type::Str;
    }

    TypeId array(NodeIdx n, TypeId hint) {
        const auto items = ast().children(n);
        const TypeId shape = base(hint);
        const bool fixed = kind(shape) == TypeKind::Array || kind(shape) == TypeKind::Slice;
        const bool known = fixed || kind(shape) == TypeKind::List;
        const TypeId item = known ? types_.arg(shape) : types_.new_var(VarKind::Any);
        Want w{item, {}};
        for (const NodeIdx i : items) {
            const TypeId t = expr(i, &w);
            if (!known && w.from.end == 0 && t != type::Error) w.from = at(i);
        }
        if (!fixed) {
            const TypeId t = types_.make(TypeKind::List, {item});
            later(Later::Known, n, t);
            return t;
        }
        return types_.make(TypeKind::Array, {item}, static_cast<std::uint32_t>(items.size()));
    }

    // ---- Operators ----

    TypeId unary(NodeIdx n, TypeId hint) {
        const NodeIdx c = ast().child(n, 0);
        switch (ast().op(n)) {
        case Tok::Minus: {
            TypeId t;
            if (ast().kind(c) == NodeKind::Number) t = info(c).type = types_.shallow(number(c, hint, true));
            else t = operand(c, hint);
            if (t == type::Error) return t;
            if (!is_numeric(t)) {
                diag_.report(msg("E0230"), at(n), {"-", name(t)});
                return type::Error;
            }
            later(Later::Signed, n, t);
            return t;
        }
        case Tok::Tilde: {
            const TypeId t = operand(c, hint);
            if (t == type::Error) return t;
            if (!is_numeric(t)) {
                diag_.report(msg("E0230"), at(n), {"~", name(t)});
                return type::Error;
            }
            later(Later::Integer, n, t);
            return t;
        }
        case Tok::KwNot: condition(c); return type::Bool;
        case Tok::KwTry: {
            const TypeId t = raw(c, hint);
            if (t == type::Error) return t;
            if (kind(t) != TypeKind::Result) {
                diag_.report(msg("E0217"), at(n), {"try"});
                return t;
            }
            const FnDecl& f = *cx_->fn;
            const TypeId e = types_.arg(t, 1);
            const NodeIdx sig = ast().child(f.node, 1), written = ast().child(sig, 3);
            if (f.error == type::None) {
                Diagnostic& d = diag_.report(msg("E0215"), at(n), {name(e), f.infers_result || f.result == type::Void ? "-> void ! " + name(e) : "! " + name(e)});
                d.note(0, at(ast().child(sig, 0)));
            } else if (becomes_error(e, f.error)) {
                info(n).index = 1;
                later(Later::Show, n, e);
            } else if (!types_.unify(e, f.error, at(n))) {
                diag_.report(msg("E0216"), at(n), {name(e), name(f.error)}).note(0, at(written));
            }
            return types_.arg(t, 0);
        }
        case Tok::KwView: {
            const TypeId t = expr(c);
            return t == type::Error ? t : types_.view(base(t));
        }
        case Tok::KwInout: {
            const TypeId t = expr(c);
            if (t == type::Error || !content_changeable(c)) return type::Error;
            const NodeIdx p = peel(c);
            return types_.make(TypeKind::Inout, {base(ast().kind(p) == NodeKind::Index ? info(p).type : t)});
        }
        default: not_yet(n, "comptime"); return type::Error;
        }
    }

    TypeId binary(NodeIdx n, TypeId hint) {
        const NodeIdx l = ast().child(n, 0), r = ast().child(n, 1);
        const Tok op = ast().op(n);
        if (op == Tok::KwAnd || op == Tok::KwOr) {
            condition(l);
            const std::set<std::uint32_t> before = cx_->narrowed;
            facts(l, op == Tok::KwAnd, cx_->narrowed);
            condition(r);
            cx_->narrowed = before;
            return type::Bool;
        }
        const bool equality = op == Tok::EqualEqual || op == Tok::BangEqual;
        if (equality && (is_none(l) || is_none(r))) {
            const NodeIdx none = is_none(l) ? l : r, value = is_none(l) ? r : l;
            TypeId t = expr(value);
            const NodeIdx p = peel(value);
            if (info(p).narrowed) { // the whole value is asked for
                info(p).narrowed = false;
                t = cx_->fn->locals[info(p).index].type;
                for (NodeIdx q = value;; q = ast().child(q, 0)) {
                    info(q).type = t;
                    if (q == p) break;
                }
            }
            if (kind(base(t)) != TypeKind::Optional && t != type::Error) diag_.report(msg("E0293"), at(n), {name(t)});
            info(none).type = base(t);
            return type::Bool;
        }
        const bool compares = equality || op == Tok::Less || op == Tok::LessEqual || op == Tok::Greater || op == Tok::GreaterEqual;
        TypeId a = operand(l, compares ? type::None : hint);
        TypeId b = operand(r, a);
        if (a == type::Error || b == type::Error) return compares ? type::Bool : type::Error;
        if (is_text(a) && is_text(b)) {
            if (compares) return type::Bool;
            diag_.report(msg("E0231"), at(n));
            return type::String;
        }
        for (const auto& [side, t] : {std::pair(l, a), std::pair(r, b)}) {
            if (kind(t) != TypeKind::Optional) continue;
            mismatch(side, t, {side == l && kind(b) != TypeKind::Optional ? b : types_.arg(t), {}});
            return compares ? type::Bool : type::Error;
        }
        if (!types_.unify(a, b, at(r))) {
            // The side that is not a plain number decides.
            const bool left_open = types_.kind(a) == TypeKind::Var;
            mismatch(left_open ? l : r, left_open ? a : b, {left_open ? b : a, at(left_open ? r : l)});
            return compares ? type::Bool : type::Error;
        }
        a = types_.shallow(a);
        if (is_numeric(a)) {
            if (is_bit_operator(op)) later(Later::Integer, n, a);
            return compares ? type::Bool : a;
        }
        if (equality && has_equal(a)) return type::Bool;
        if (equality) diag_.report(msg("E0283"), at(n), {name(a)});
        else diag_.report(msg("E0230"), at(n), {std::string(operator_text(op)), name(a)});
        return compares ? type::Bool : type::Error;
    }

    TypeId coalesce(NodeIdx n, TypeId hint) {
        const NodeIdx l = ast().child(n, 0), r = ast().child(n, 1);
        const TypeId t = expr(l);
        const std::set<std::uint32_t> before = cx_->narrowed;
        const NodeKind k = ast().kind(r);
        const bool leaves = k == NodeKind::Return || k == NodeKind::Break || k == NodeKind::Continue;
        if (kind(t) != TypeKind::Optional) {
            if (t != type::Error) diag_.report(msg("E0218"), at(l), {name(t)});
            if (leaves) statement(r);
            else expr(r);
            return t;
        }
        const TypeId inner = types_.shallow(types_.arg(t));
        if (leaves) {
            statement(r);
            cx_->narrowed = before;
            return inner;
        }
        const TypeId other = no_failure(r, raw(r, is_open(inner) && hint != type::None ? hint : inner));
        cx_->narrowed = common(before, cx_->narrowed);
        TypeId result = inner;
        if (kind(other) == TypeKind::Optional) result = t;
        else if (kind(inner) == TypeKind::View && is_text(base(inner)) && is_text(base(other))) result = type::Str;
        else if (kind(inner) == TypeKind::View && kind(other) != TypeKind::View && program_.is_copy(base(inner))) result = base(inner);
        coerce(r, other, {result, at(l)});
        return result;
    }

    TypeId catch_error(NodeIdx n, TypeId hint) {
        const NodeIdx value = ast().child(n, 0), bound = ast().child(n, 1), handler = ast().child(n, 2);
        const TypeId t = raw(value, hint);
        TypeId good = t, bad = type::Error;
        if (kind(t) == TypeKind::Result) {
            good = types_.shallow(types_.arg(t, 0));
            bad = types_.arg(t, 1);
        } else if (t != type::Error) {
            diag_.report(msg("E0217"), at(value), {"catch"});
        }
        const std::size_t visible = cx_->scope.size();
        if (bound != kNoNode) declare(bound, bad, n, at(value));
        const std::set<std::uint32_t> before = cx_->narrowed;
        if (ast().kind(handler) == NodeKind::Block) {
            const bool falls = block(handler);
            if (falls && good != type::Void && good != type::Error)
                diag_.report(msg("E0271"), at(handler), {name(good)}).note(0, at(value));
            cx_->narrowed = falls ? common(before, cx_->narrowed) : before;
        } else if (good == type::Void || good == type::Error) {
            expr(handler);
        } else {
            const Want w{good, at(value)};
            expr(handler, &w);
            cx_->narrowed = common(before, cx_->narrowed);
        }
        cx_->scope.resize(visible);
        return good;
    }

    TypeId using_region(NodeIdx n, TypeId hint) {
        const NodeIdx value = ast().child(n, 0), region = ast().child(n, 1);
        const TypeId t = no_failure(value, raw(value, hint));
        const TypeId r = expr(region);
        if (base(r) != type::Region && r != type::Error) diag_.report(msg("E0285"), at(region), {name(r)});
        const NodeIdx p = peel(value);
        bool allocates = (ast().kind(p) == NodeKind::Text && t == type::String && ast().children(p).size() > 1) ||
                         (ast().kind(p) == NodeKind::Array && kind(t) == TypeKind::List);
        if (ast().kind(p) == NodeKind::Call && info(p).ref == RefKind::Builtin) {
            const auto b = static_cast<Builtin>(info(p).index);
            allocates = b == Builtin::New || b == Builtin::WithCapacity || b == Builtin::Copy || b == Builtin::Format;
        }
        if (!allocates && t != type::Error) diag_.report(msg("E0284"), at(value));
        return t;
    }

    // ---- Places ----

    bool is_place(NodeIdx n) {
        n = peel(n);
        switch (ast().kind(n)) {
        case NodeKind::Name: return info(n).ref == RefKind::Local;
        case NodeKind::Member:
            if (info(n).ref != RefKind::Field) return false;
            [[fallthrough]];
        case NodeKind::Index: {
            const NodeIdx b = ast().child(n, 0);
            return base(info(b).type) != info(b).type || is_place(b);
        }
        default: return false;
        }
    }

    // For code that changes what is in this place, and does not only give the place another value. `var v = view x` may
    // look at something else later, but it never changes x.
    bool content_changeable(NodeIdx n) {
        n = peel(n);
        const TypeId t = types_.shallow(info(n).type);
        // `inout xs[1..]` lends a part of xs, so there it is xs that counts. No list holds views (rule 1).
        const bool part = ast().kind(n) == NodeKind::Index;
        if (part || (kind(t) != TypeKind::View && t != type::Str)) return changeable(n);
        Diagnostic& d = diag_.report(msg("E0245"), at(n), {source(n)});
        if (ast().kind(n) == NodeKind::Name && info(n).ref == RefKind::Local) d.note(0, cx_->fn->locals[info(n).index].at);
        return false;
    }

    // Reports it when the code may not change this place.
    bool changeable(NodeIdx n) {
        n = peel(n);
        const TypeId t = types_.shallow(info(n).type);
        switch (ast().kind(n)) {
        case NodeKind::Name: {
            if (info(n).ref != RefKind::Local) break;
            const Local& l = cx_->fn->locals[info(n).index];
            const TypeId lt = types_.shallow(l.type);
            if (kind(lt) == TypeKind::Inout || l.changes) return true;
            const std::string word = text(l.name);
            if (kind(lt) == TypeKind::View || lt == type::Str || ast().kind(l.node) == NodeKind::For || ast().kind(l.node) == NodeKind::Arm) {
                diag_.report(msg("E0245"), at(n), {word}).note(0, l.at);
            } else if (l.is_param) {
                diag_.report(msg("E0244"), at(n), {word, name(lt)}).note(0, l.at);
            } else {
                Diagnostic& d = diag_.report(msg("E0243"), at(n), {word});
                d.note(0, l.at);
                if (ast().kind(l.node) == NodeKind::Let) {
                    const Span s = at(l.node);
                    d.fix({s.file, s.start, s.start + 3}, "var");
                }
            }
            return false;
        }
        case NodeKind::Member: case NodeKind::Index: {
            if (ast().kind(n) == NodeKind::Member && info(n).ref != RefKind::Field) break;
            if (kind(t) == TypeKind::Inout) return true;
            const NodeIdx b = ast().child(n, 0);
            const TypeId bt = types_.shallow(info(b).type);
            if (kind(bt) == TypeKind::Inout) return true;
            if (kind(bt) == TypeKind::View || bt == type::Str) {
                Diagnostic& d = diag_.report(msg("E0245"), at(n), {source(b)});
                if (const NodeIdx p = peel(b); ast().kind(p) == NodeKind::Name) d.note(0, cx_->fn->locals[info(p).index].at);
                return false;
            }
            return changeable(b);
        }
        default:
            if (kind(t) == TypeKind::Inout) return true;
        }
        if (t != type::Error) diag_.report(msg("E0246"), at(n));
        return false;
    }

    bool has_length(TypeId t) const {
        switch (kind(t)) {
        case TypeKind::Str: case TypeKind::String: case TypeKind::List: case TypeKind::Slice: case TypeKind::Array:
        case TypeKind::Map: case TypeKind::Pool:
            return true;
        default: return false;
        }
    }

    TypeId member(NodeIdx n) {
        const NodeIdx b = ast().child(n, 0), word = ast().child(n, 1);
        const SymId w = ast().name(word);
        if (const std::uint32_t m = module_at(b); m != kNoIndex) {
            const Declared* d = resolver_.find_in_module(m, w, cx_->module, at(word));
            return d == nullptr ? type::Error : use_declared(n, *d, text(w));
        }
        if (const TypeId t = type_at(b); t != type::None) {
            if (kind(t) != TypeKind::Enum) {
                if (t != type::Error) diag_.report(msg("E0269"), at(n), {source(n)});
                return type::Error;
            }
            const std::uint32_t c = find_case(t, word);
            if (c == kNoIndex) return type::Error;
            const auto& fields = program_.enums[types_.data(t)].cases[c].fields;
            if (!fields.empty()) argument_count(n, text(w), fields.size(), 0, program_.enums[types_.data(t)].module, program_.enums[types_.data(t)].cases[c].node);
            info(n).ref = RefKind::Case;
            info(n).index = c;
            return t;
        }
        const TypeId t = expr(b);
        const TypeId owner = base(t);
        if (owner == type::Error) return owner;
        if (word_is(w, "len") && has_length(owner)) {
            info(n).ref = RefKind::Builtin;
            info(n).index = static_cast<std::uint32_t>(Builtin::Len);
            return type::Usize;
        }
        if (kind(owner) == TypeKind::Struct) {
            const StructDecl& s = program_.structs[types_.data(owner)];
            for (std::size_t i = 0; i < s.fields.size(); ++i) {
                if (s.fields[i].name != w) continue;
                if (!s.fields[i].pub && s.module != cx_->module)
                    diag_.report(msg("E0208"), at(word), {text(w), program_.modules[s.module].name})
                        .note(0, program_.modules[s.module].ast.span(program_.modules[s.module].ast.child(s.fields[i].node, 0)));
                info(n).ref = RefKind::Field;
                info(n).index = static_cast<std::uint32_t>(i);
                return program_.field_type(owner, s.fields[i]);
            }
        }
        const std::vector<std::string> known = members(owner);
        if (std::find(known.begin(), known.end(), text(w) + "()") != known.end()) {
            diag_.report(msg("E0228"), at(word), {text(w)}).fix(end_of(at(word)), "()");
            return type::Error;
        }
        no_member(word, t, known);
        return type::Error;
    }

    void no_member(NodeIdx word, TypeId t, const std::vector<std::string>& known) {
        if (kind(t) == TypeKind::Optional) {
            diag_.report(msg("E0294"), at(word), {name(t), source(word)});
            return;
        }
        std::string all;
        for (const std::string& k : known) all += (all.empty() ? "`" : ", `") + k + '`';
        if (is_open(t)) diag_.report(msg("E0219"), at(word));
        else if (all.empty()) diag_.report(msg("E0295"), at(word), {name(t), source(word)});
        else diag_.report(msg("E0226"), at(word), {name(t), source(word), all});
    }

    // The fields and functions that a value of this type has, for messages.
    std::vector<std::string> members(TypeId t) const {
        const auto split = [](std::string_view words) {
            std::vector<std::string> out;
            while (!words.empty()) {
                const std::size_t end = std::min(words.find(' '), words.size());
                out.emplace_back(words.substr(0, end));
                words.remove_prefix(std::min(end + 1, words.size()));
            }
            return out;
        };
        switch (kind(t)) {
        case TypeKind::Str: return split("len lines() split() trim() contains() find() starts_with() ends_with() replace() upper() lower() parse() copy()");
        case TypeKind::String: return split("len lines() split() trim() contains() find() starts_with() ends_with() replace() upper() lower() parse() copy() push() try_push() as_str() clear()");
        case TypeKind::List: return split("len append() pop() get() swap() sort() reverse() find() contains() join() clear() copy() try_append()");
        case TypeKind::Slice: case TypeKind::Array: return split("len get() swap() sort() reverse() find() contains() join() copy()");
        case TypeKind::Map:
            if (program_.is_set(t)) return split("len insert() remove() contains() union() common() without() clear() copy()");
            return split("len insert() get() get_mut() add() remove() contains() clear() copy() try_insert()");
        case TypeKind::Pool: return split("len insert() get() get_mut() remove() clear() copy()");
        case TypeKind::Region: return split("reset()");
        case TypeKind::Raw: return split("is_null() text() copy_bytes()");
        case TypeKind::CStr: return split("is_null() text()");
        case TypeKind::F32: case TypeKind::F64: return split("fixed()");
        case TypeKind::Struct: {
            std::vector<std::string> out;
            const StructDecl& s = program_.structs[types_.data(types_.shallow(t))];
            const bool inside = cx_->module == s.module;
            for (const Field& f : s.fields)
                if (f.pub || inside) out.push_back(text(f.name));
            for (const std::uint32_t m : s.methods)
                if ((program_.functions[m].pub || inside) && program_.functions[m].has_self && m != s.drop)
                    out.push_back(text(program_.functions[m].name) + "()");
            return out;
        }
        default: return {};
        }
    }

    TypeId index(NodeIdx n) {
        const NodeIdx b = ast().child(n, 0), i = ast().child(n, 1);
        const TypeId t = expr(b);
        const TypeId owner = base(t);
        const bool is_range = ast().kind(i) == NodeKind::Range;
        const Want w{type::Usize, {}};
        if (is_range) {
            range(i, type::Usize);
            info(i).type = types_.make(TypeKind::Range, {type::Usize});
        }
        switch (kind(owner)) {
        case TypeKind::List: case TypeKind::Slice: case TypeKind::Array:
            if (!is_range) {
                expr(i, &w);
                return types_.arg(owner);
            }
            return types_.view(types_.make(TypeKind::Slice, {types_.arg(owner)}));
        case TypeKind::Str: case TypeKind::String:
            if (is_range) return type::Str;
            expr(i);
            diag_.report(msg("E0282"), at(n), {source(b)});
            return type::Error;
        case TypeKind::Map: {
            if (!is_range) expr(i);
            if (program_.is_set(owner)) diag_.report(msg("E0297", "set"), at(b));
            else diag_.report(msg("E0296"), at(n), {source(b), source(i)});
            return type::Error;
        }
        case TypeKind::Error: return type::Error;
        default:
            if (!is_range) expr(i);
            if (types_.kind(owner) == TypeKind::Pieces) diag_.report(msg("E0297", "pieces"), at(b));
            else diag_.report(msg("E0297"), at(b), {name(t)});
            return type::Error;
        }
    }

    // ---- Names in front of a "." ----

    std::uint32_t module_at(NodeIdx n) const {
        if (ast().kind(n) != NodeKind::Name || find_local(ast().name(n)) != kNoIndex) return kNoIndex;
        const Declared* d = resolver_.find(cx_->module, ast().name(n));
        return d != nullptr && d->kind == RefKind::Module ? d->index : kNoIndex;
    }

    // The type that this code names, or None when it is a value.
    TypeId type_at(NodeIdx n) {
        NodeIdx args = kNoNode, path = n;
        if (ast().kind(n) == NodeKind::Generic) {
            path = ast().child(n, 0);
            args = ast().child(n, 1);
        }
        std::vector<NodeIdx> parts;
        if (ast().kind(path) == NodeKind::Name) {
            if (find_local(ast().name(path)) != kNoIndex) return type::None;
            parts = {path};
        } else if (ast().kind(path) == NodeKind::Member) {
            const std::uint32_t m = module_at(ast().child(path, 0));
            if (m == kNoIndex) return type::None;
            const auto& declared = program_.modules[m].names;
            const auto it = declared.find(ast().name(ast().child(path, 1)));
            if (it == declared.end() || it->second.kind != RefKind::Type) return type::None;
            parts = {ast().child(path, 0), ast().child(path, 1)};
        } else {
            return type::None;
        }
        const TypeId t = resolver_.named_type(place(), parts, args, true);
        if (t != type::None) {
            info(n).ref = RefKind::Type;
            info(n).type = t;
        }
        return t;
    }

    std::uint32_t find_case(TypeId t, NodeIdx word) {
        const EnumDecl& e = program_.enums[types_.data(t)];
        std::string all;
        for (std::size_t i = 0; i < e.cases.size(); ++i) {
            if (e.cases[i].name == ast().name(word)) return static_cast<std::uint32_t>(i);
            all += (all.empty() ? "`" : ", `") + text(e.cases[i].name) + '`';
        }
        diag_.report(msg("E0237"), at(word), {name(t), source(word), all});
        return kNoIndex;
    }

    TypeId struct_value(NodeIdx n, TypeId hint) {
        const NodeIdx written = ast().child(n, 0);
        TypeId t = types_.shallow(hint);
        if (written != kNoNode) {
            t = type_at(written);
            if (t == type::None) {
                diag_.report(msg("E0268"), at(written), {source(written)});
                t = type::Error;
            }
        } else if (kind(t) != TypeKind::Struct && t != type::Error) {
            diag_.report(msg("E0236"), at(n));
            t = type::Error;
        }
        const auto inits = ast().children(n).subspan(1);
        if (kind(t) != TypeKind::Struct) {
            for (const NodeIdx i : inits) expr(ast().child(i, 1));
            if (t != type::Error) diag_.report(msg("E0298"), at(written), {name(t)});
            return type::Error;
        }
        const StructDecl& s = program_.structs[types_.data(t)];
        const Ast& home = program_.modules[s.module].ast;
        std::vector<NodeIdx> given(s.fields.size(), kNoNode);
        for (const NodeIdx i : inits) {
            const NodeIdx word = ast().child(i, 0), value = ast().child(i, 1);
            const auto f = std::find_if(s.fields.begin(), s.fields.end(), [&](const Field& x) { return x.name == ast().name(word); });
            if (f == s.fields.end()) {
                expr(value);
                no_member(word, t, members(t));
                continue;
            }
            const auto at_field = static_cast<std::size_t>(f - s.fields.begin());
            if (!f->pub && s.module != cx_->module)
                diag_.report(msg("E0208"), at(word), {text(f->name), program_.modules[s.module].name}).note(0, home.span(f->node));
            if (given[at_field] != kNoNode) diag_.report(msg("E0235"), at(word), {text(f->name)}).note(0, at(given[at_field]));
            given[at_field] = word;
            info(i).index = static_cast<std::uint32_t>(at_field);
            const Want w{program_.field_type(t, *f), home.span(home.child(f->node, 1))};
            expr(value, &w);
        }
        std::string missing;
        for (std::size_t i = 0; i < s.fields.size(); ++i)
            if (given[i] == kNoNode && s.fields[i].value == kNoNode) missing += (missing.empty() ? "`" : ", `") + text(s.fields[i].name) + '`';
        if (!missing.empty()) diag_.report(msg("E0234"), at(n), {name(t), missing}).note(0, home.span(home.child(s.node, 1)));
        return t;
    }

    // ---- Calls ----

    void argument_count(NodeIdx n, const std::string& what, std::size_t needed, std::size_t given, std::uint32_t module, NodeIdx declared) {
        const auto values = [](std::size_t count) { return std::to_string(count) + (count == 1 ? " value" : " values"); };
        Diagnostic& d = diag_.report(msg("E0223"), at(n), {what, values(needed), values(given)});
        if (declared != kNoNode) {
            const Ast& home = program_.modules[module].ast;
            d.note(0, home.span(home.kind(declared) == NodeKind::Fn ? home.child(home.child(declared, 1), 0) : declared));
        }
    }

    void check_all(std::span<const NodeIdx> args) {
        for (const NodeIdx a : args) expr(ast().kind(a) == NodeKind::NamedArg ? ast().child(a, 1) : a);
    }

    TypeId call(NodeIdx n, TypeId hint) {
        const NodeIdx callee = ast().child(n, 0);
        const auto args = ast().children(n).subspan(1);
        NodeIdx c = callee, type_args = kNoNode;
        if (ast().kind(c) == NodeKind::Generic) {
            type_args = ast().child(c, 1);
            c = ast().child(c, 0);
        }
        if (ast().kind(c) == NodeKind::Name) {
            const SymId word = ast().name(c);
            const Declared* d = find_local(word) == kNoIndex ? resolver_.find(cx_->module, word) : nullptr;
            if (d != nullptr) return call_declared(n, *d, type_args, args);
            if (find_local(word) == kNoIndex) {
                if (const TypeId t = plain_function(n, names_.text(word), args, hint); t != type::None) return t;
                if (resolver_.named_type(place(), std::span(&c, 1), type_args, true) == type::None) use_name(c); // reports it
                else if (names_.text(word) == "str" || names_.text(word) == "String") diag_.report(msg("E0290", "text"), at(callee), {source(callee)});
                else diag_.report(msg("E0290"), at(callee), {source(callee)});
            } else {
                expr(c);
                diag_.report(msg("E0225"), at(callee), {source(callee)});
            }
            check_all(args);
            return type::Error;
        }
        if (ast().kind(c) != NodeKind::Member) {
            const TypeId t = expr(c);
            if (t != type::Error) diag_.report(msg("E0225"), at(callee), {source(callee)});
            check_all(args);
            return type::Error;
        }
        const NodeIdx b = ast().child(c, 0), word = ast().child(c, 1);
        if (const std::uint32_t m = module_at(b); m != kNoIndex) {
            const Declared* d = resolver_.find_in_module(m, ast().name(word), cx_->module, at(word));
            if (d != nullptr) return call_declared(n, *d, type_args, args);
            check_all(args);
            return type::Error;
        }
        TypeId t = type_at(b);
        if (t == type::Error) {
            check_all(args);
            return t;
        }
        if (t != type::None) return call_on_type(n, t, word, type_args, args);
        return method(n, b, word, type_args, args);
    }

    TypeId call_declared(NodeIdx n, const Declared& d, NodeIdx type_args, std::span<const NodeIdx> args) {
        if (d.kind == RefKind::Function) return call_function(n, d.index, {}, type_args, args, kNoNode);
        const std::string word = source(ast().child(n, 0));
        diag_.report(d.kind == RefKind::Type ? msg("E0290") : msg("E0225"), at(ast().child(n, 0)), {word});
        check_all(args);
        return type::Error;
    }

    // `owner_args` are the type arguments of the struct, for its functions.
    TypeId call_function(NodeIdx n, std::uint32_t index, std::vector<TypeId> owner_args, NodeIdx written_args,
                         std::span<const NodeIdx> args, NodeIdx self) {
        FnDecl& f = program_.functions[index];
        f.was_called = true;
        if (f.header != kNoIndex) only_trusted(n, "call `" + text(f.name) + "`, a C function");
        const std::string fn_name = text(f.name);
        const Ast& home = program_.modules[f.module].ast;
        std::vector<TypeId> with = std::move(owner_args);
        if (written_args != kNoNode) {
            const std::size_t own = f.type_params.size() - with.size();
            const auto written = ast().children(written_args);
            if (written.size() != own)
                diag_.report(msg("E0265"), at(written_args), {fn_name, std::to_string(own), std::to_string(written.size())});
            for (const NodeIdx a : written)
                if (with.size() < f.type_params.size()) with.push_back(resolver_.type_of(place(), a));
        }
        while (with.size() < f.type_params.size()) with.push_back(types_.new_var(VarKind::Any));

        // Which argument belongs to which parameter.
        const std::size_t skip = self == kNoNode ? 0 : 1, count = f.params.size();
        std::vector<NodeIdx> given(count, kNoNode);
        std::size_t next = skip;
        bool fine = true;
        for (const NodeIdx a : args) {
            if (ast().kind(a) != NodeKind::NamedArg) {
                if (next < count && given[next] == kNoNode) given[next] = a;
                else fine = false;
                ++next;
                continue;
            }
            const NodeIdx word = ast().child(a, 0);
            const auto p = std::find_if(f.params.begin(), f.params.end(), [&](const ParamDecl& x) { return x.name == ast().name(word); });
            const auto i = static_cast<std::size_t>(p - f.params.begin());
            if (p == f.params.end() || i < skip || given[i] != kNoNode) {
                diag_.report(msg("E0224"), at(word), {source(word)});
                check_all(args);
                return type::Error;
            }
            given[i] = ast().child(a, 1);
            info(a).index = static_cast<std::uint32_t>(i);
        }
        for (std::size_t i = skip; i < count; ++i) fine = fine && given[i] != kNoNode;
        if (!fine) {
            argument_count(n, fn_name, count - skip, args.size(), f.module, f.node);
            check_all(args);
            return type::Error;
        }

        for (const TypeId t : with) later(Later::Known, n, t);
        if (self != kNoNode) receiver(self, types_.substitute(f.params[0].type, f.type_params, with), text(f.name));
        if (f.check == Builtin::TestEqual) { // a `String` and a `str` can be equal, so both are read as `str`
            const TypeId have = base(no_failure(given[0], raw(given[0], type::None)));
            types_.unify(with[0], is_text(have) ? type::Str : have, at(given[0]));
            coerce(given[0], types_.shallow(info(given[0]).type), {with[0], {}});
            later(Later::Equal, n, with[0]);
            const Want w{with[0], at(given[0])};
            expr(given[1], &w);
            return called(n, index, with);
        }
        if (f.check == Builtin::TestNear && !types_.unify(with[0], types_.new_var(VarKind::Float), at(n)))
            diag_.report(msg("E0210"), at(written_args), {"a type such as `f64`", name(with[0])});
        for (std::size_t i = skip; i < count; ++i) {
            ParamDecl& p = f.params[i];
            if (p.inferred) {
                inferred_argument(f, p, given[i]);
                continue;
            }
            const NodeIdx t = home.child(p.node, 1);
            if (f.header != kNoIndex && p.type == type::CStr) { // a text gets a copy with a zero byte, until the call ends
                const TypeId have = no_failure(given[i], raw(given[i], type::None));
                const Want text{is_text(base(have)) ? type::Str : type::CStr, home.span(t)};
                coerce(given[i], have, text);
                continue;
            }
            const Want w{types_.substitute(p.type, f.type_params, with), t == kNoNode ? home.span(p.node) : home.span(t)};
            if (ast().kind(given[i]) == NodeKind::Unary && ast().op(given[i]) == Tok::KwInout && kind(w.type) != TypeKind::Inout) {
                expr(given[i]);
                diag_.report(msg("E0248"), at(given[i]), {text(p.name)}).note(0, w.from).fix(
                    {at(given[i]).file, at(given[i]).start, at(ast().child(given[i], 0)).start}, "");
                continue;
            }
            expr(given[i], &w);
        }
        return called(n, index, with);
    }

    TypeId called(NodeIdx n, std::uint32_t index, const std::vector<TypeId>& with) {
        const FnDecl& f = program_.functions[index];
        if (f.infers_result && f.state == FnDecl::State::New) function(index);
        info(n).ref = RefKind::Function;
        info(n).index = index;
        info(n).type_args = list(with);
        const TypeId result = types_.substitute(f.result, f.type_params, with);
        if (f.error == type::None) return result;
        return types_.make(TypeKind::Result, {result, types_.substitute(f.error, f.type_params, with)});
    }

    void only_trusted(NodeIdx n, const std::string& what) {
        const FnDecl& f = *cx_->fn;
        if (f.trusted || f.node == kNoNode) return;
        const NodeIdx sig = signature_of(ast(), f.node);
        Diagnostic& d = diag_.report(msg("E0342"), at(ast().child(n, 0)), {what});
        d.note(0, at(ast().child(sig, 0)));
    }

    // The first call decides the type of a parameter that has none. Reading needs no copy, so a container is viewed.
    void inferred_argument(FnDecl& f, ParamDecl& p, NodeIdx arg) {
        const TypeId have = no_failure(arg, raw(arg, is_open(p.type) ? type::None : p.type));
        if (have == type::Error) return;
        if (is_open(p.type)) {
            TypeId t = have;
            if (is_text(base(have)) && kind(have) != TypeKind::Inout) t = type::Str;
            else if (kind(have) != TypeKind::Inout && !program_.is_copy(have)) t = types_.view(have);
            if (t == type::Void) {
                diag_.report(msg("E0280"), at(arg));
                return;
            }
            types_.unify(p.type, t, at(arg));
            p.decided_at = at(arg);
        }
        info(arg).want = p.type;
        if (fits_type(have, p.type, at(arg))) return;
        info(arg).want = type::Error;
        const Ast& home = program_.modules[f.module].ast;
        Diagnostic& d = diag_.report(msg("E0222"), at(arg), {name(p.type), name(have), text(p.name)});
        d.note(0, p.decided_at);
        for (const ParamDecl& q : f.params)
            if (q.inferred && !is_open(q.type)) d.fix(end_of(home.span(home.child(q.node, 0))), ": " + name(q.type));
    }

    // The value in front of the "." in `value.f()`. Changing it needs no mark there.
    void receiver(NodeIdx n, TypeId want, const std::string& fn_name) {
        const TypeId have = info(n).type;
        if (kind(want) == TypeKind::Inout && kind(have) != TypeKind::Inout) {
            info(n).want = content_changeable(n) ? want : type::Error;
            types_.unify(base(have), base(want), at(n));
            return;
        }
        static_cast<void>(fn_name);
        coerce(n, have, {want, {}});
    }

    TypeId builtin(NodeIdx n, Builtin b, TypeId result) {
        info(n).ref = RefKind::Builtin;
        info(n).index = static_cast<std::uint32_t>(b);
        return result;
    }

    // Checks arguments that must be given in order.
    bool arguments(NodeIdx n, std::string_view fn_name, std::span<const NodeIdx> args, std::span<const TypeId> want) {
        bool named = false;
        for (const NodeIdx a : args)
            if (ast().kind(a) == NodeKind::NamedArg) named = true;
        if (args.size() != want.size() || named) {
            if (named) check_all(args);
            if (named) diag_.report(msg("E0224"), at(n), {source(ast().child(n, 0))});
            else argument_count(n, std::string(fn_name), want.size(), args.size(), 0, kNoNode);
            if (!named) check_all(args);
            return false;
        }
        for (std::size_t i = 0; i < args.size(); ++i) {
            const Want w{want[i], {}};
            expr(args[i], &w);
        }
        return true;
    }

    bool arguments(NodeIdx n, std::string_view fn_name, std::span<const NodeIdx> args, std::initializer_list<TypeId> want) {
        return arguments(n, fn_name, args, std::span(want.begin(), want.size()));
    }

    // print, format and conversions such as u8(x). None when the name is something else.
    TypeId plain_function(NodeIdx n, std::string_view word, std::span<const NodeIdx> args, TypeId hint) {
        static_cast<void>(hint);
        if (word == "print" || word == "format") {
            const bool print = word == "print";
            if (args.size() != 1 || ast().kind(args[0]) == NodeKind::NamedArg) {
                check_all(args);
                argument_count(n, std::string(word), 1, args.size(), 0, kNoNode);
            } else {
                const TypeId t = expr(args[0]);
                if (t == type::Void) diag_.report(msg("E0280"), at(args[0]));
                else later(Later::Show, args[0], t);
            }
            return builtin(n, print ? Builtin::Print : Builtin::Format, print ? type::Void : type::String);
        }
        if (program_.modules[cx_->module].is_std)
            for (std::size_t i = 0; i < std::size(kStdFunctions); ++i) {
                const StdFunction& f = kStdFunctions[i];
                if (word != f.word) continue;
                std::vector<TypeId> want;
                for (std::size_t p = 0; p < f.params.size() && f.params[p] != type::None; ++p)
                    want.push_back(static_cast<int>(p) == f.changes ? types_.make(TypeKind::Inout, {f.params[p]}) : f.params[p]);
                arguments(n, word, args, want);
                return builtin(n, static_cast<Builtin>(static_cast<std::size_t>(Builtin::ReadFile) + i), f.result);
            }
        if (word == "rawptr") return address_of(n, args);
        TypeId to = type::None;
        for (TypeId t = id_of(TypeKind::I8); t <= type::F64; ++t)
            if (name(t) == word) to = t;
        if (to == type::None && word != "bool") { // c_int, and names of numbers from a C header
            const NodeIdx c = ast().child(n, 0);
            to = resolver_.named_type(place(), std::span(&c, 1), kNoNode, true);
            if (!is_number(to)) to = type::None;
        }
        if (to == type::None) return to;
        if (args.size() != 1 || ast().kind(args[0]) == NodeKind::NamedArg) {
            check_all(args);
            argument_count(n, std::string(word), 1, args.size(), 0, kNoNode);
            return to;
        }
        const NodeIdx p = peel(args[0]);
        const bool literal = ast().kind(p) == NodeKind::Number;
        const TypeId t = operand(args[0], literal ? to : type::None);
        if (!is_numeric(t) && t != type::Error) {
            if (is_text(t)) diag_.report(msg("E0210", "text"), at(args[0]), {name(to), source(args[0])});
            else diag_.report(msg("E0210"), at(args[0]), {"a number", name(t)});
        }
        return builtin(n, Builtin::Convert, to);
    }

    // Does `==` work for two values of this type?
    bool has_equal(TypeId t) const {
        return is_numeric(t) || is_text(t) || t == type::Bool || kind(t) == TypeKind::Handle || program_.is_plain_enum(t);
    }

    // rawptr(view xs), rawptr(inout x)
    TypeId address_of(NodeIdx n, std::span<const NodeIdx> args) {
        only_trusted(n, "take an address");
        if (args.size() != 1 || ast().kind(args[0]) == NodeKind::NamedArg) {
            check_all(args);
            argument_count(n, "rawptr", 1, args.size(), 0, kNoNode);
            return type::Raw;
        }
        const TypeId t = expr(args[0]);
        const TypeId of = base(t);
        const TypeKind k = kind(of);
        const bool many = k == TypeKind::List || k == TypeKind::Slice || k == TypeKind::Array;
        const bool marked = kind(t) == TypeKind::Inout || kind(t) == TypeKind::View;
        if (t == type::Error) return type::Raw;
        if (is_text(of)) {
            if (kind(t) == TypeKind::Inout) diag_.report(msg("E0343"), at(args[0]), {name(t)});
            else info(args[0]).want = type::Str;
        } else if (!marked) {
            diag_.report(msg("E0343", "mark"), at(args[0]), {name(t)});
        } else {
            later(Later::Memory, args[0], many ? types_.arg(of) : of);
        }
        return builtin(n, Builtin::RawOf, type::Raw);
    }

    TypeId call_on_type(NodeIdx n, TypeId t, NodeIdx word, NodeIdx type_args, std::span<const NodeIdx> args) {
        const std::string_view w = names_.text(ast().name(word));
        switch (kind(t)) {
        case TypeKind::List: case TypeKind::Map: case TypeKind::Pool: case TypeKind::String:
            later(Later::Known, n, t);
            if (kind(t) == TypeKind::Map) later(Later::MapKey, n, types_.arg(t));
            if (w == "new") {
                arguments(n, w, args, {});
                return builtin(n, Builtin::New, t);
            }
            if (w == "with_capacity") {
                arguments(n, w, args, {type::Usize});
                return builtin(n, Builtin::WithCapacity, t);
            }
            check_all(args);
            diag_.report(msg("E0226"), at(word), {name(t), std::string(w), "`new()`, `with_capacity()`"});
            return type::Error;
        case TypeKind::Enum: {
            const std::uint32_t c = find_case(t, word);
            if (c == kNoIndex) {
                check_all(args);
                return type::Error;
            }
            const EnumDecl& e = program_.enums[types_.data(t)];
            const Ast& home = program_.modules[e.module].ast;
            const std::vector<Field>& fields = e.cases[c].fields;
            std::vector<bool> given(fields.size());
            std::size_t next = 0;
            bool fine = args.size() == fields.size() && !fields.empty();
            for (const NodeIdx a : args) {
                NodeIdx value = a;
                std::size_t i = next++;
                if (ast().kind(a) == NodeKind::NamedArg) {
                    value = ast().child(a, 1);
                    const SymId wanted = ast().name(ast().child(a, 0));
                    i = 0;
                    while (i < fields.size() && fields[i].name != wanted) ++i;
                    info(a).index = static_cast<std::uint32_t>(i);
                    if (i == fields.size()) {
                        diag_.report(msg("E0224"), at(ast().child(a, 0)), {text(wanted)});
                        expr(value);
                        return type::Error;
                    }
                }
                if (i >= fields.size() || given[i]) {
                    fine = false;
                    expr(value);
                    continue;
                }
                given[i] = true;
                const Want want{program_.field_type(t, fields[i]), home.span(home.child(fields[i].node, 1))};
                expr(value, &want);
            }
            if (!fine) argument_count(n, std::string(w), fields.size(), args.size(), e.module, e.cases[c].node);
            info(n).ref = RefKind::Case;
            info(n).index = c;
            return t;
        }
        case TypeKind::Struct: {
            const StructDecl& s = program_.structs[types_.data(t)];
            for (const std::uint32_t m : s.methods) {
                const FnDecl& f = program_.functions[m];
                if (f.name != ast().name(word)) continue;
                if (!visible(f, word)) break;
                if (f.has_self) {
                    diag_.report(msg("E0229"), at(word), {std::string(w), name(t)});
                    break;
                }
                return call_function(n, m, {types_.args(t).begin(), types_.args(t).end()}, type_args, args, kNoNode);
            }
            check_all(args);
            if (diag_.error_count() == 0 || diag_.all().back().span() != at(word)) {
                std::string all;
                for (const std::uint32_t m : s.methods)
                    if (!program_.functions[m].has_self) all += (all.empty() ? "`" : ", `") + text(program_.functions[m].name) + "()`";
                if (all.empty()) diag_.report(msg("E0295"), at(word), {name(t), std::string(w)});
                else diag_.report(msg("E0226"), at(word), {name(t), std::string(w), all});
            }
            return type::Error;
        }
        case TypeKind::Raw: case TypeKind::CStr:
            if (w == "null") {
                arguments(n, w, args, {});
                return builtin(n, Builtin::RawNull, t);
            }
            check_all(args);
            diag_.report(msg("E0226"), at(word), {name(t), std::string(w), "`null()`"});
            return type::Error;
        default:
            check_all(args);
            diag_.report(msg("E0295"), at(word), {name(t), std::string(w)});
            return type::Error;
        }
    }

    bool visible(const FnDecl& f, NodeIdx word) {
        if (f.pub || f.module == cx_->module) return true;
        const Ast& home = program_.modules[f.module].ast;
        diag_.report(msg("E0208"), at(word), {text(f.name), program_.modules[f.module].name})
            .note(0, home.span(home.child(home.child(f.node, 1), 0)));
        return false;
    }

    // What a key looks like when it is only looked up.
    TypeId key_to_find(TypeId key) { return types_.shallow(key) == type::String ? type::Str : types_.view(key); }

    // A map that does not know its key type yet learns it from the first key.
    void learn_key(TypeId key, std::span<const NodeIdx> args) {
        if (!is_open(key) || args.empty()) return;
        const TypeId t = expr(args[0]);
        types_.unify(key, is_text(base(t)) ? type::String : base(t), at(args[0]));
    }

    TypeId method(NodeIdx n, NodeIdx self, NodeIdx word, NodeIdx type_args, std::span<const NodeIdx> args) {
        const TypeId t = expr(self);
        const TypeId owner = base(t);
        if (owner == type::Error) {
            check_all(args);
            return owner;
        }
        const std::string_view w = names_.text(ast().name(word));
        const auto reads = [&] { info(self).want = is_text(owner) ? type::Str : types_.view(owner); };
        const auto changes = [&] {
            if (kind(t) == TypeKind::Inout) return;
            info(self).want = content_changeable(self) ? types_.make(TypeKind::Inout, {owner}) : type::Error;
        };
        const auto can_fail = [&](TypeId good) {
            return types_.make(TypeKind::Result, {good, types_.make(TypeKind::Enum, {}, program_.alloc_error)});
        };
        const auto optional = [&](TypeId of) { return types_.make(TypeKind::Optional, {of}); };
        const TypeKind k = kind(owner);

        if (k == TypeKind::Struct) {
            const StructDecl& s = program_.structs[types_.data(owner)];
            for (const std::uint32_t m : s.methods) {
                const FnDecl& f = program_.functions[m];
                if (f.name != ast().name(word)) continue;
                if (m == s.drop) diag_.report(msg("E0286"), at(n));
                else if (!f.has_self) diag_.report(msg("E0287"), at(word), {std::string(w), name(owner)});
                else if (visible(f, word))
                    return call_function(n, m, {types_.args(owner).begin(), types_.args(owner).end()}, type_args, args, self);
                check_all(args);
                return type::Error;
            }
        }
        if (w == "copy" && k != TypeKind::Region) {
            later(Later::Copy, n, owner);
            info(self).want = is_text(owner) ? type::Str : types_.view(owner);
            arguments(n, w, args, {});
            if (is_text(owner)) return builtin(n, Builtin::Copy, type::String);
            if (k == TypeKind::Slice) return builtin(n, Builtin::Copy, types_.make(TypeKind::List, {types_.arg(owner)}));
            return builtin(n, Builtin::Copy, owner);
        }
        if (is_text(owner)) {
            if (w == "lines") return reads(), arguments(n, w, args, {}), builtin(n, Builtin::TextLines, type::Pieces);
            if (w == "trim") return reads(), arguments(n, w, args, {}), builtin(n, Builtin::TextTrim, type::Str);
            if (w == "as_str") return reads(), arguments(n, w, args, {}), builtin(n, Builtin::TextAsStr, type::Str);
            if (w == "contains") return reads(), arguments(n, w, args, {type::Str}), builtin(n, Builtin::TextContains, type::Bool);
            if (w == "split") {
                reads();
                if (args.empty()) return builtin(n, Builtin::TextSplit, type::Pieces);
                arguments(n, w, args, {type::Str});
                return builtin(n, Builtin::TextSplit, type::Pieces);
            }
            if (w == "find") return reads(), arguments(n, w, args, {type::Str}), builtin(n, Builtin::TextFind, optional(type::Usize));
            if (w == "starts_with") return reads(), arguments(n, w, args, {type::Str}), builtin(n, Builtin::TextStartsWith, type::Bool);
            if (w == "ends_with") return reads(), arguments(n, w, args, {type::Str}), builtin(n, Builtin::TextEndsWith, type::Bool);
            if (w == "replace") return reads(), arguments(n, w, args, {type::Str, type::Str}), builtin(n, Builtin::TextReplace, type::String);
            if (w == "upper") return reads(), arguments(n, w, args, {}), builtin(n, Builtin::TextUpper, type::String);
            if (w == "lower") return reads(), arguments(n, w, args, {}), builtin(n, Builtin::TextLower, type::String);
            if (w == "parse") {
                reads();
                arguments(n, w, args, {});
                TypeId number = types_.new_var(VarKind::Any);
                if (type_args != kNoNode) {
                    const auto written = ast().children(type_args);
                    if (written.size() != 1) diag_.report(msg("E0265"), at(type_args), {"parse", "1", std::to_string(written.size())});
                    number = resolver_.type_of(place(), written[0]);
                }
                later(Later::Known, n, number);
                later(Later::Number, type_args == kNoNode ? n : ast().children(type_args)[0], number);
                return builtin(n, Builtin::TextParse, types_.make(TypeKind::Result, {number, types_.make(TypeKind::Enum, {}, program_.number_error)}));
            }
            if (owner == type::String && w == "push") return changes(), arguments(n, w, args, {type::Str}), builtin(n, Builtin::TextPush, type::Void);
            if (owner == type::String && w == "try_push")
                return changes(), arguments(n, w, args, {type::Str}), builtin(n, Builtin::TextTryPush, can_fail(type::Void));
            if (owner == type::String && w == "clear") return changes(), arguments(n, w, args, {}), builtin(n, Builtin::Clear, type::Void);
        }
        if (w == "fixed" && (is_float(owner) || (k == TypeKind::Var && types_.var_kind(owner) == VarKind::Float))) {
            info(self).want = owner;
            return arguments(n, w, args, {type::Usize}), builtin(n, Builtin::FloatFixed, type::String);
        }
        if (k == TypeKind::List || k == TypeKind::Slice || k == TypeKind::Array) {
            const TypeId item = types_.arg(owner);
            if (w == "get") return reads(), arguments(n, w, args, {type::Usize}), builtin(n, Builtin::ListGet, optional(types_.view(item)));
            if (w == "sort") return later(Later::Order, n, item), changes(), arguments(n, w, args, {}), builtin(n, Builtin::ListSort, type::Void);
            if (w == "reverse") return changes(), arguments(n, w, args, {}), builtin(n, Builtin::ListReverse, type::Void);
            if (w == "find" || w == "contains") {
                later(Later::Equal, n, item);
                reads();
                learn_key(item, args);
                arguments(n, w, args, {types_.shallow(item) == type::String ? type::Str : item}); // everything else with == is a plain value
                return w == "find" ? builtin(n, Builtin::ListFind, optional(type::Usize)) : builtin(n, Builtin::ListContains, type::Bool);
            }
            if (w == "join") {
                if (is_open(item)) types_.unify(item, type::String, at(n));
                if (!is_text(base(item))) diag_.report(msg("E0230"), at(word), {"join", name(item)});
                return reads(), arguments(n, w, args, {type::Str}), builtin(n, Builtin::ListJoin, type::String);
            }
            if (w == "swap") return changes(), arguments(n, w, args, {type::Usize, type::Usize}), builtin(n, Builtin::ListSwap, type::Void);
            if (k == TypeKind::List) {
                if (w == "append") return changes(), arguments(n, w, args, {item}), builtin(n, Builtin::ListAppend, type::Void);
                if (w == "try_append") return changes(), arguments(n, w, args, {item}), builtin(n, Builtin::ListTryAppend, can_fail(type::Void));
                if (w == "pop") return changes(), arguments(n, w, args, {}), builtin(n, Builtin::ListPop, optional(item));
                if (w == "clear") return changes(), arguments(n, w, args, {}), builtin(n, Builtin::Clear, type::Void);
            }
        }
        if (k == TypeKind::Map) {
            const TypeId key = types_.arg(owner, 0), value = types_.arg(owner, 1);
            learn_key(key, args);
            const TypeId look = key_to_find(key);
            if (program_.is_set(owner)) {
                if (w == "insert") return changes(), arguments(n, w, args, {key}), builtin(n, Builtin::SetInsert, type::Bool);
                if (w == "remove") return changes(), arguments(n, w, args, {look}), builtin(n, Builtin::SetRemove, type::Bool);
                for (const auto& [method, b] : {std::pair("union", Builtin::SetUnion), std::pair("common", Builtin::SetCommon), std::pair("without", Builtin::SetWithout)})
                    if (w == method) return reads(), arguments(n, w, args, {types_.view(owner)}), builtin(n, b, owner);
                if (w == "contains") return reads(), arguments(n, w, args, {look}), builtin(n, Builtin::MapContains, type::Bool);
                if (w == "clear") return changes(), arguments(n, w, args, {}), builtin(n, Builtin::Clear, type::Void);
                check_all(args);
                no_member(word, t, members(owner));
                return type::Error;
            }
            if (w == "insert") return changes(), arguments(n, w, args, {key, value}), builtin(n, Builtin::MapInsert, optional(value));
            if (w == "try_insert") return changes(), arguments(n, w, args, {key, value}), builtin(n, Builtin::MapTryInsert, can_fail(optional(value)));
            if (w == "get") return reads(), arguments(n, w, args, {look}), builtin(n, Builtin::MapGet, optional(types_.view(value)));
            if (w == "get_mut") return changes(), arguments(n, w, args, {look}), builtin(n, Builtin::MapGetMut, optional(types_.make(TypeKind::Inout, {value})));
            if (w == "remove") return changes(), arguments(n, w, args, {look}), builtin(n, Builtin::MapRemove, optional(value));
            if (w == "contains") return reads(), arguments(n, w, args, {look}), builtin(n, Builtin::MapContains, type::Bool);
            if (w == "clear") return changes(), arguments(n, w, args, {}), builtin(n, Builtin::Clear, type::Void);
            if (w == "add") {
                if (is_open(value)) types_.unify(value, types_.new_var(VarKind::Integer), at(n));
                changes();
                arguments(n, w, args, {look, value});
                if (!is_numeric(value)) diag_.report(msg("E0230"), at(word), {"add", name(value)});
                return builtin(n, Builtin::MapAdd, type::Void);
            }
        }
        if (k == TypeKind::Pool) {
            const TypeId item = types_.arg(owner), handle = types_.make(TypeKind::Handle, {item});
            if (w == "insert") return changes(), arguments(n, w, args, {item}), builtin(n, Builtin::PoolInsert, handle);
            if (w == "get") return reads(), arguments(n, w, args, {handle}), builtin(n, Builtin::PoolGet, optional(types_.view(item)));
            if (w == "get_mut") return changes(), arguments(n, w, args, {handle}), builtin(n, Builtin::PoolGetMut, optional(types_.make(TypeKind::Inout, {item})));
            if (w == "remove") return changes(), arguments(n, w, args, {handle}), builtin(n, Builtin::PoolRemove, optional(item));
            if (w == "clear") return changes(), arguments(n, w, args, {}), builtin(n, Builtin::Clear, type::Void);
        }
        if (owner == type::Raw || owner == type::CStr) {
            if (w == "is_null") return arguments(n, w, args, {}), builtin(n, Builtin::RawIsNull, type::Bool);
            if (w == "text") {
                only_trusted(n, "read memory at an address");
                return arguments(n, w, args, {}), builtin(n, Builtin::CText, optional(type::String));
            }
            if (w == "copy_bytes" && owner == type::Raw) {
                only_trusted(n, "read memory at an address");
                return arguments(n, w, args, {type::Usize}), builtin(n, Builtin::RawBytes, types_.make(TypeKind::List, {type::U8}));
            }
        }
        if (k == TypeKind::Region && w == "reset") return changes(), arguments(n, w, args, {}), builtin(n, Builtin::RegionReset, type::Void);

        check_all(args);
        // Methods of SPEC 3.5 that come in a later step.
        constexpr std::string_view later_lists[] = {"split_at", "with_two", "retain", "filter", "map", "sum", "count", "collect", "sort_by"};
        const auto is_later = [&](const auto& list) { return std::find(std::begin(list), std::end(list), w) != std::end(list); };
        const bool many = k == TypeKind::List || k == TypeKind::Slice || k == TypeKind::Array || k == TypeKind::Pieces;
        if ((many && is_later(later_lists))) {
            diag_.report(msg("E0205"), at(word), {std::string(w) + "()"});
            return type::Error;
        }
        const std::vector<std::string> known = members(owner);
        if (std::find(known.begin(), known.end(), std::string(w)) != known.end()) {
            const Span whole = at(n);
            diag_.report(msg("E0227"), at(word), {std::string(w), name(owner)}).fix({whole.file, at(word).end, whole.end}, "");
            return type::Error;
        }
        no_member(word, t, known);
        return type::Error;
    }

    // ---- match ----

    TypeId match(NodeIdx n, bool statement, const Want* want) {
        const NodeIdx subject = ast().child(n, 0);
        const TypeId t = expr(subject);
        const TypeId whole = base(t);
        const bool borrowed = is_place(subject) || whole != t;
        const bool optional = kind(whole) == TypeKind::Optional;
        const TypeId value = optional ? types_.shallow(types_.arg(whole)) : whole;
        const TypeId inner = base(value); // of ?view T
        std::vector<bool> cases(kind(inner) == TypeKind::Enum ? program_.enums[types_.data(inner)].cases.size() : 0);
        bool none = false, yes = false, no = false, all = false;
        std::set<std::string> seen;

        TypeId result = want == nullptr ? type::None : types_.shallow(want->type);
        Span result_from = want == nullptr ? Span{} : want->from;
        bool falls = false;
        const std::set<std::uint32_t> before = cx_->narrowed;
        std::set<std::uint32_t> after;

        for (const NodeIdx arm : ast().children(n).subspan(1)) {
            const NodeIdx patterns = ast().child(arm, 0), guard = ast().child(arm, 1), body = ast().child(arm, 2);
            const std::size_t visible = cx_->scope.size();
            cx_->narrowed = before;
            const auto list = ast().children(patterns);
            bool several = false; // reported already
            for (const NodeIdx p : list) {
                const bool sure = guard == kNoNode;
                bool repeated = all;
                const auto cover = [&](auto&& flag) {
                    repeated = repeated || flag;
                    if (sure) flag = true;
                };
                const auto wrong = [&](const char* found) {
                    if (whole != type::Error) diag_.report(msg("E0241"), at(p), {name(t), found}).note(0, at(subject));
                };
                switch (ast().kind(p)) {
                case NodeKind::Literal:
                    if (ast().op(p) == Tok::KwNone) {
                        if (!optional) wrong("`none`");
                        cover(none);
                    } else {
                        if (inner != type::Bool) wrong("`true` or `false`");
                        if (ast().op(p) == Tok::KwTrue) cover(yes);
                        else cover(no);
                    }
                    info(p).type = type::Bool;
                    break;
                case NodeKind::Number: {
                    if (!is_numeric(inner)) wrong("a number");
                    else {
                        const TypeId have = info(p).type = number(p, inner, false);
                        if (!types_.unify(have, inner, at(subject))) wrong("a number with a `.`");
                    }
                    if (sure && !seen.insert(source(p)).second) repeated = true;
                    break;
                }
                case NodeKind::Text: case NodeKind::RawText:
                    if (!is_text(inner)) wrong("a text");
                    if (ast().children(p).size() > 1) not_yet(p, "a text with values as a pattern");
                    else if (ast().kind(p) == NodeKind::Text) interpolated(p, type::None);
                    info(p).type = type::Str;
                    if (sure && !seen.insert(source(p)).second) repeated = true;
                    break;
                case NodeKind::CasePattern: {
                    const auto path = ast().children(ast().child(p, 0));
                    const NodeIdx bound = ast().child(p, 1), last = path.back();
                    const std::string word = source(last);
                    if (path.size() == 1 && bound == kNoNode && !(word[0] >= 'A' && word[0] <= 'Z')) {
                        cover(all);
                        if (word == "_") break;
                        if (list.size() > 1 && !std::exchange(several, true)) diag_.report(msg("E0291"), at(p), {word});
                        TypeId b = optional && none ? value : whole;
                        if (borrowed) b = types_.view(b);
                        declare(last, b, arm, at(subject));
                        info(p).index = optional && none ? 1 : 0; // 1: the value inside the optional
                        break;
                    }
                    if (inner == type::Error) break;
                    if (kind(inner) != TypeKind::Enum) {
                        wrong("an enum case");
                        break;
                    }
                    if (path.size() > 1 && !names_enum(path, inner)) {
                        wrong("a case of another enum");
                        break;
                    }
                    const std::uint32_t c = find_case(inner, last);
                    if (c == kNoIndex) break;
                    cover(cases[c]);
                    info(p).ref = RefKind::Case;
                    info(p).index = c;
                    info(p).type = inner;
                    if (bound == kNoNode) break;
                    const EnumDecl& e = program_.enums[types_.data(inner)];
                    const auto names = ast().children(bound);
                    if (names.size() != e.cases[c].fields.size()) {
                        argument_count(bound, word, e.cases[c].fields.size(), names.size(), e.module, e.cases[c].node);
                        for (const NodeIdx b : names) declare(b, type::Error, arm, at(subject));
                        break;
                    }
                    if (list.size() > 1 && !std::exchange(several, true)) diag_.report(msg("E0291"), at(bound), {source(names[0])});
                    for (std::size_t i = 0; i < names.size(); ++i) {
                        const TypeId f = program_.field_type(inner, e.cases[c].fields[i]);
                        declare(names[i], borrowed || inner != value ? types_.view(f) : f, arm, at(subject));
                    }
                    break;
                }
                default: break;
                }
                if (repeated) diag_.report(msg("E0240"), at(p));
            }
            if (guard != kNoNode) {
                condition(guard);
                facts(guard, true, cx_->narrowed);
            }
            bool arm_falls = true;
            if (ast().kind(body) == NodeKind::Block) {
                arm_falls = block(body);
                if (arm_falls && !statement && result != type::Void)
                    diag_.report(msg("E0271"), at(body), {result == type::None ? "this match" : name(result)}).note(0, at(subject));
            } else if (statement) {
                arm_falls = ast().kind(body) != NodeKind::Match || match_statement(body);
                if (ast().kind(body) != NodeKind::Match) expr(body);
            } else {
                const Want w{result, result_from};
                const TypeId have = expr(body, result == type::None ? nullptr : &w);
                if (result == type::None && have != type::Never && have != type::Error) {
                    result = info(body).want = have;
                    result_from = at(body);
                }
            }
            if (arm_falls) after = falls ? common(after, cx_->narrowed) : cx_->narrowed;
            falls = falls || arm_falls;
            cx_->scope.resize(visible);
        }
        cx_->narrowed = falls ? after : before;

        std::string missing;
        const auto miss = [&](const std::string& what) { missing += (missing.empty() ? "`" : ", `") + what + '`'; };
        if (!all && whole != type::Error) {
            if (optional && !none) miss("none");
            if (inner == type::Bool) {
                if (!yes) miss("true");
                if (!no) miss("false");
            } else if (kind(inner) == TypeKind::Enum) {
                for (std::size_t i = 0; i < cases.size(); ++i)
                    if (!cases[i]) miss(text(program_.enums[types_.data(inner)].cases[i].name));
            } else if (inner != type::Error) {
                miss("_");
            }
        }
        if (!missing.empty()) diag_.report(msg("E0239"), at(subject), {missing});
        if (statement) return falls ? type::Void : type::Never;
        if (result == type::None) return falls ? type::Error : type::Never;
        return result;
    }

    bool match_statement(NodeIdx n) {
        info(n).type = match(n, true, nullptr);
        return info(n).type != type::Never;
    }

    // `Color.Red` or `shapes.Color.Red`: is it the enum of the value?
    bool names_enum(std::span<const NodeIdx> path, TypeId t) {
        const Declared* d = resolver_.find(cx_->module, ast().name(path[0]));
        if (path.size() == 3 && d != nullptr && d->kind == RefKind::Module)
            d = resolver_.find_in_module(d->index, ast().name(path[1]), cx_->module, at(path[1]));
        return d != nullptr && d->kind == RefKind::Type && d->is_enum && d->index == types_.data(t);
    }

    // ---- When all code has been read ----

    // The values that fields have when none is given.
    void defaults() {
        for (std::uint32_t i = 0; i < program_.structs.size(); ++i) {
            const StructDecl& s = program_.structs[i];
            FnDecl nowhere;
            nowhere.module = s.module;
            nowhere.node = s.node;
            nowhere.type_params = s.params;
            nowhere.owner = i;
            Context cx;
            cx.module = s.module;
            cx.fn = &nowhere;
            cx_ = &cx;
            for (const Field& f : s.fields) {
                if (f.value == kNoNode) continue;
                const Want w{f.type, at(ast().child(f.node, 1))};
                if (!is_simple(f.value)) {
                    not_yet(f.value, "a default value that calls a function or has statements");
                    continue;
                }
                expr(f.value, &w);
            }
            cx_ = nullptr;
        }
    }

    bool is_simple(NodeIdx n) const {
        switch (ast().kind(n)) {
        case NodeKind::Match: case NodeKind::Catch: case NodeKind::Coalesce: case NodeKind::Closure: return false;
        case NodeKind::Call: {
            // Only `List<T>.new()`, `rawptr.null()` and similar.
            const NodeIdx c = ast().child(n, 0);
            return ast().kind(c) == NodeKind::Member && ast().children(n).size() == 1 &&
                   (word_is(ast().name(ast().child(c, 1)), "new") || word_is(ast().name(ast().child(c, 1)), "null"));
        }
        default:
            for (const NodeIdx c : ast().children(n))
                if (!is_simple(c)) return false;
            return true;
        }
    }

    bool open_inside(TypeId t) {
        t = types_.resolve(t);
        return types_.has_vars(t);
    }

    void finish() {
        types_.settle_numbers();
        std::set<std::pair<std::uint32_t, NodeIdx>> told; // one message for each place
        for (const Check& c : checks_) {
            const TypeId t = types_.resolve(c.type);
            if (t == type::Error || t == type::Never) continue;
            const Span where = program_.modules[c.module].ast.span(c.node);
            switch (c.what) {
            case Later::Range: case Later::NegativeRange: {
                if (!is_integer(t)) break;
                DiagnosticEngine quiet(sources_); // the number itself was checked before
                const std::string_view digits = sources_.file(where.file).text().substr(where.start, where.end - where.start);
                ConstValue v = number_value(digits, where, quiet);
                if (c.what == Later::NegativeRange) v = whole(v.magnitude, true);
                if (!fits(v, t)) diag_.report(msg("E0255"), where, {to_text(v), name(t), lowest(t), highest(t)});
                break;
            }
            case Later::Signed:
                if (is_integer(t) && !is_signed(t)) diag_.report(msg("E0299"), where, {name(t)});
                break;
            case Later::Integer:
                if (!is_integer(t)) diag_.report(msg("E0230"), where, {"an operator on whole numbers", name(t)});
                break;
            case Later::Order:
                if (!open_inside(t) && !is_number(t) && !is_text(t)) diag_.report(msg("E0230"), where, {"sort", name(t)});
                break;
            case Later::Equal:
                if (!open_inside(t) && !has_equal(t)) diag_.report(msg("E0283"), where, {name(t)});
                break;
            case Later::Number:
                if (!open_inside(t) && !is_number(t)) diag_.report(msg("E0210"), where, {"a number", name(t)});
                break;
            case Later::Show:
                if (open_inside(t)) break; // reported below
                if (!program_.shows(t)) diag_.report(msg("E0238"), where, {name(t)});
                break;
            case Later::Copy:
                if (!program_.copies(t)) diag_.report(msg("E0276"), where, {name(t)});
                break;
            case Later::Memory:
                if (!open_inside(t) && !is_c_plain(program_, t)) diag_.report(msg("E0343"), where, {name(t)});
                break;
            case Later::MapKey:
                if (!is_integer(t) && t != type::Bool && !is_text(t) && types_.kind(t) != TypeKind::Var) {
                    const bool set = program_.is_set(base(program_.modules[c.module].info[c.node].type));
                    if (told.emplace(c.module, c.node).second) diag_.report(set ? msg("E0260", "set") : msg("E0260"), where, {name(t)});
                }
                break;
            case Later::Known:
                if (open_inside(t) && told.emplace(c.module, c.node).second) diag_.report(msg("E0219"), where);
                break;
            }
        }
        for (FnDecl& f : program_.functions) {
            for (ParamDecl& p : f.params) p.type = types_.resolve(p.type);
            f.result = types_.resolve(f.result);
            for (Local& l : f.locals) {
                l.type = types_.resolve(l.type);
                if (types_.has_vars(l.type) && !diag_.has_errors()) diag_.report(msg("E0219"), l.at);
            }
        }
        for (Module& m : program_.modules)
            for (NodeInfo& i : m.info) {
                i.type = types_.resolve(i.type);
                i.want = types_.resolve(i.want);
            }
        for (std::vector<TypeId>& l : program_.type_lists)
            for (TypeId& t : l) t = types_.resolve(t);
    }

    SourceManager& sources_;
    Interner& names_;
    DiagnosticEngine& diag_;
    Program& program_;
    TypeTable& types_;
    Resolver& resolver_;
    Context* cx_ = nullptr;
    std::vector<Check> checks_;
};

} // namespace

Program analyze(SourceManager& sources, FileId main, Interner& names, DiagnosticEngine& diag, FileReader read, bool needs_main, HeaderReader read_header,
                std::optional<std::string> root) {
    Program program;
    Resolver resolver(sources, names, diag, program, std::move(read), std::move(read_header));
    resolver.load(main, std::move(root));
    // Without all declarations, most messages about the code inside functions would be wrong.
    if (!diag.has_errors()) Checker(sources, names, diag, program, resolver).run(needs_main);
    if (!diag.has_errors()) check_exports(program, names, diag);
    return program;
}

} // namespace gijk
