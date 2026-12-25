// The types of a program. Each different type is one number, so comparing types is comparing integers.
#pragma once

#include "core/source.hpp"

#include <cstdint>
#include <initializer_list>
#include <map>
#include <span>
#include <string_view>
#include <vector>

namespace gijk {

using TypeId = std::uint32_t;

enum class TypeKind : std::uint8_t {
    None,  // no type is known or needed
    Error, // the type of code with a mistake that was already reported; it fits everywhere
    Never, // the type of code that does not go on, such as a block that ends with return
    Void,
    Bool,
    I8, I16, I32, I64, Isize, U8, U16, U32, U64, Usize,
    F32, F64,
    Str,    // a view of a text
    String, // a text that owns its memory
    Region,
    Pieces, // what lines() and split() give: views of a text, one after the other
    Raw,    // rawptr: an address of C. Nobody checks it
    CStr,   // c_str: the address of a text of C, with a zero byte at its end

    // The kinds from here on have more data; those above are also their own TypeId.
    Optional, // args: T
    Result,   // args: T, E. Only as the type of a call, never of a stored value
    View,     // args: T
    Inout,    // args: T
    Slice,    // args: T. Only inside View and Inout
    Array,    // args: T, data: length
    Tuple,    // args: items
    List,     // args: T
    Map,      // args: K, V
    Pool,     // args: T
    Handle,   // args: T
    Range,    // args: T
    Struct,   // args: type arguments, data: index in Program::structs
    Enum,     // args: type arguments, data: index in Program::enums
    Param,    // data: index in Program::type_params
    Var,      // data: index of a type that is not known yet
};

constexpr TypeId id_of(TypeKind k) { return static_cast<TypeId>(k); }

namespace type {
inline constexpr TypeId None = id_of(TypeKind::None), Error = id_of(TypeKind::Error), Never = id_of(TypeKind::Never),
                        Void = id_of(TypeKind::Void), Bool = id_of(TypeKind::Bool), I64 = id_of(TypeKind::I64),
                        U8 = id_of(TypeKind::U8), U32 = id_of(TypeKind::U32), U64 = id_of(TypeKind::U64),
                        Usize = id_of(TypeKind::Usize), F32 = id_of(TypeKind::F32), F64 = id_of(TypeKind::F64),
                        Str = id_of(TypeKind::Str), String = id_of(TypeKind::String), Region = id_of(TypeKind::Region),
                        Pieces = id_of(TypeKind::Pieces), Raw = id_of(TypeKind::Raw), CStr = id_of(TypeKind::CStr);
inline constexpr TypeId LastPlain = CStr; // these have one TypeId each and nothing inside
} // namespace type

constexpr bool is_integer(TypeId t) { return t >= id_of(TypeKind::I8) && t <= id_of(TypeKind::Usize); }
constexpr bool is_signed(TypeId t) { return t >= id_of(TypeKind::I8) && t <= id_of(TypeKind::Isize); }
constexpr bool is_float(TypeId t) { return t == type::F32 || t == type::F64; }
constexpr bool is_number(TypeId t) { return t >= id_of(TypeKind::I8) && t <= id_of(TypeKind::F64); }

// Size in bits. usize and isize count as 64, the largest they can be.
constexpr unsigned bits_of(TypeId t) {
    switch (static_cast<TypeKind>(t)) {
    case TypeKind::I8: case TypeKind::U8: return 8;
    case TypeKind::I16: case TypeKind::U16: return 16;
    case TypeKind::I32: case TypeKind::U32: case TypeKind::F32: return 32;
    default: return 64;
    }
}

// What a type that is not known yet may become.
enum class VarKind : std::uint8_t {
    Any,
    Number,  // a literal such as 5: every number type
    Integer, // a variable that was set to 5: every integer type
    Float,   // 2.5
};

class TypeTable {
public:
    TypeTable();

    TypeKind kind(TypeId t) const { return nodes_[t].kind; }
    std::uint32_t data(TypeId t) const { return nodes_[t].data; }
    std::span<const TypeId> args(TypeId t) const {
        return std::span(args_).subspan(nodes_[t].first, nodes_[t].count);
    }
    TypeId arg(TypeId t, std::size_t i = 0) const { return args(t)[i]; }
    std::size_t size() const { return nodes_.size(); }

    TypeId make(TypeKind kind, std::uint32_t data, std::span<const TypeId> args);
    TypeId make(TypeKind kind, std::initializer_list<TypeId> args, std::uint32_t data = 0) {
        return make(kind, data, std::span(args.begin(), args.size()));
    }
    // Looking at a number is the same as having it, so `view i64` is `i64`.
    TypeId view(TypeId t);

    // ---- Types that are not known yet ----
    TypeId new_var(VarKind kind);
    VarKind var_kind(TypeId var) const { return vars_[data(var)].kind; }
    Span bound_at(TypeId var) const { return vars_[data(var)].at; }
    bool has_vars(TypeId t) const { return nodes_[t].has_vars; }
    // The type with everything filled in that is known by now.
    TypeId resolve(TypeId t);
    // One step only: enough to look at the kind.
    TypeId shallow(TypeId t) const;
    // Makes two types equal, by filling in what is not known. False when they differ.
    bool unify(TypeId a, TypeId b, Span at);
    // A number literal that was stored in a variable no longer turns into a float.
    void seal(TypeId t);
    // Numbers that nothing decided become i64 or f64.
    void settle_numbers();

    // Replaces type parameters. `params` are Param types.
    TypeId substitute(TypeId t, std::span<const TypeId> params, std::span<const TypeId> with);

private:
    struct Node {
        TypeKind kind;
        bool has_vars;
        std::uint32_t data, first, count;
    };
    struct Var {
        VarKind kind;
        TypeId bound; // None while it is open
        Span at;      // the place that decided it
    };

    bool contains(TypeId t, TypeId var);
    template <class F> TypeId rebuild(TypeId t, F&& f);

    std::vector<Node> nodes_;
    std::vector<TypeId> args_;
    std::vector<Var> vars_;
    std::map<std::vector<std::uint32_t>, TypeId> ids_;
};

} // namespace gijk
