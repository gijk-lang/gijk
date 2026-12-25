#include "sema/types.hpp"

#include <utility>

namespace gijk {

TypeTable::TypeTable() {
    for (std::uint32_t k = 0; k <= id_of(TypeKind::Pieces); ++k) nodes_.push_back({static_cast<TypeKind>(k), false, 0, 0, 0});
}

TypeId TypeTable::make(TypeKind kind, std::uint32_t data, std::span<const TypeId> args) {
    std::vector<std::uint32_t> key{id_of(kind), data};
    key.insert(key.end(), args.begin(), args.end());
    if (const auto it = ids_.find(key); it != ids_.end()) return it->second;
    bool has_vars = kind == TypeKind::Var;
    for (const TypeId a : args) has_vars = has_vars || nodes_[a].has_vars;
    const auto id = static_cast<TypeId>(nodes_.size());
    nodes_.push_back({kind, has_vars, data, static_cast<std::uint32_t>(args_.size()), static_cast<std::uint32_t>(args.size())});
    args_.insert(args_.end(), key.begin() + 2, key.end()); // not from `args`, which may point into args_
    ids_.emplace(std::move(key), id);
    return id;
}

TypeId TypeTable::view(TypeId t) {
    t = shallow(t);
    switch (kind(t)) {
    case TypeKind::Optional: case TypeKind::Result: case TypeKind::Slice: case TypeKind::Array: case TypeKind::Tuple:
    case TypeKind::List: case TypeKind::Map: case TypeKind::Pool: case TypeKind::Struct: case TypeKind::Enum:
    case TypeKind::Param: case TypeKind::String: case TypeKind::Region:
        return make(TypeKind::View, {t});
    case TypeKind::Var: return var_kind(t) == VarKind::Any ? make(TypeKind::View, {t}) : t;
    default: return t;
    }
}

TypeId TypeTable::new_var(VarKind kind) {
    vars_.push_back({kind, type::None, {}});
    return make(TypeKind::Var, {}, static_cast<std::uint32_t>(vars_.size() - 1));
}

TypeId TypeTable::shallow(TypeId t) const {
    while (kind(t) == TypeKind::Var && vars_[data(t)].bound != type::None) t = vars_[data(t)].bound;
    return t;
}

template <class F> TypeId TypeTable::rebuild(TypeId t, F&& f) {
    const std::span<const TypeId> old = args(t);
    std::vector<TypeId> fresh(old.begin(), old.end());
    bool changed = false;
    for (TypeId& a : fresh) {
        const TypeId b = f(a);
        changed = changed || a != b;
        a = b;
    }
    if (kind(t) == TypeKind::View) return view(fresh[0]);
    return changed ? make(kind(t), data(t), fresh) : t;
}

TypeId TypeTable::resolve(TypeId t) {
    t = shallow(t);
    if (!has_vars(t) || kind(t) == TypeKind::Var) return t;
    return rebuild(t, [this](TypeId a) { return resolve(a); });
}

TypeId TypeTable::substitute(TypeId t, std::span<const TypeId> params, std::span<const TypeId> with) {
    t = shallow(t);
    if (params.empty()) return t;
    for (std::size_t i = 0; i < params.size(); ++i)
        if (params[i] == t) return with[i];
    if (args(t).empty()) return t;
    return rebuild(t, [&](TypeId a) { return substitute(a, params, with); });
}

bool TypeTable::contains(TypeId t, TypeId var) {
    t = shallow(t);
    if (t == var) return true;
    for (std::size_t i = 0; i < nodes_[t].count; ++i)
        if (contains(arg(t, i), var)) return true;
    return false;
}

bool TypeTable::unify(TypeId a, TypeId b, Span at) {
    a = shallow(a);
    b = shallow(b);
    if (a == b || a == type::Error || b == type::Error) return true;
    if (kind(a) != TypeKind::Var && kind(b) == TypeKind::Var) std::swap(a, b);
    if (kind(a) == TypeKind::Var) {
        if (kind(b) == TypeKind::Var) {
            // The stricter one stays open.
            VarKind ka = var_kind(a), kb = var_kind(b);
            if (kb < ka) {
                std::swap(a, b);
                std::swap(ka, kb);
            }
            if (ka == VarKind::Integer && kb == VarKind::Float) return false;
        } else {
            const VarKind k = var_kind(a);
            if (k == VarKind::Number && !is_number(b)) return false;
            if (k == VarKind::Integer && !is_integer(b)) return false;
            if (k == VarKind::Float && !is_float(b)) return false;
            if (contains(b, a)) return false;
        }
        vars_[data(a)].bound = b;
        vars_[data(a)].at = at;
        return true;
    }
    if (kind(a) != kind(b) || data(a) != data(b) || args(a).size() != args(b).size() || args(a).empty()) return false;
    for (std::size_t i = 0; i < args(a).size(); ++i)
        if (!unify(arg(a, i), arg(b, i), at)) return false;
    return true;
}

void TypeTable::seal(TypeId t) {
    t = shallow(t);
    if (kind(t) == TypeKind::Var && var_kind(t) == VarKind::Number) vars_[data(t)].kind = VarKind::Integer;
    for (std::size_t i = 0; i < nodes_[t].count; ++i) seal(arg(t, i));
}

void TypeTable::settle_numbers() {
    for (Var& v : vars_)
        if (v.bound == type::None && v.kind != VarKind::Any) v.bound = v.kind == VarKind::Float ? type::F64 : type::I64;
}

} // namespace gijk
