#include "sema/program.hpp"

#include <algorithm>
#include <array>

namespace gijk {

bool Program::is_copy(TypeId t) {
    t = types.shallow(t);
    const auto all_args = [&] {
        for (std::size_t i = 0; i < types.args(t).size(); ++i)
            if (!is_copy(types.arg(t, i))) return false;
        return true;
    };
    switch (types.kind(t)) {
    case TypeKind::String: case TypeKind::Region: case TypeKind::List: case TypeKind::Map: case TypeKind::Pool:
    case TypeKind::Param:
        return false;
    case TypeKind::Var: return types.var_kind(t) != VarKind::Any;
    case TypeKind::Optional: case TypeKind::Result: case TypeKind::Array: case TypeKind::Tuple: return all_args();
    case TypeKind::Struct: {
        const std::uint32_t d = types.data(t);
        if (structs[d].drop != kNoIndex) return false;
        for (const Field& f : structs[d].fields)
            if (!is_copy(field_type(t, f))) return false;
        return true;
    }
    case TypeKind::Enum: {
        const std::uint32_t d = types.data(t);
        for (const EnumCase& c : enums[d].cases)
            for (const Field& f : c.fields)
                if (!is_copy(field_type(t, f))) return false;
        return true;
    }
    default: return true;
    }
}

bool Program::borrows(TypeId t) const {
    t = types.shallow(t);
    switch (types.kind(t)) {
    case TypeKind::View: case TypeKind::Inout: case TypeKind::Str: case TypeKind::Pieces: return true;
    case TypeKind::Handle: return false; // it only remembers a number
    default:
        for (const TypeId a : types.args(t))
            if (borrows(a)) return true;
        return false;
    }
}

bool Program::copies(TypeId t, unsigned depth) {
    t = types.shallow(t);
    switch (types.kind(t)) {
    case TypeKind::Region: case TypeKind::Param: case TypeKind::Inout: return false;
    case TypeKind::Struct: case TypeKind::Enum: {
        if (depth > 20) return true;
        const std::uint32_t d = types.data(t);
        if (types.kind(t) == TypeKind::Struct) {
            if (structs[d].drop != kNoIndex) return false;
            for (const Field& f : structs[d].fields)
                if (!copies(field_type(t, f), depth + 1)) return false;
            return true;
        }
        for (const EnumCase& c : enums[d].cases)
            for (const Field& f : c.fields)
                if (!copies(field_type(t, f), depth + 1)) return false;
        return true;
    }
    default:
        for (std::size_t i = 0; i < types.args(t).size(); ++i)
            if (!copies(types.arg(t, i), depth + 1)) return false;
        return true;
    }
}

namespace {

constexpr std::array<std::string_view, 23> kPlain{"_",   "_",     "nothing", "void", "bool", "i8",    "i16",
                                                  "i32", "i64",   "isize",   "u8",   "u16",  "u32",   "u64",
                                                  "usize", "f32", "f64",     "str",  "String", "Region", "lines of text", "rawptr", "c_str"};
static_assert(kPlain.size() == type::LastPlain + 1);

std::string joined(const Program& p, const Interner& names, TypeId t) {
    std::string out;
    for (const TypeId a : p.types.args(t)) {
        if (!out.empty()) out += ", ";
        out += type_name(p, names, a);
    }
    return out;
}

} // namespace

bool Program::shows(TypeId t, unsigned depth) {
    t = types.shallow(t);
    switch (types.kind(t)) {
    case TypeKind::Region: case TypeKind::Pieces: case TypeKind::Raw: case TypeKind::CStr: case TypeKind::Handle: case TypeKind::Range: case TypeKind::Param:
    case TypeKind::Var: case TypeKind::Void: case TypeKind::Pool:
        return false;
    case TypeKind::Struct: case TypeKind::Enum: {
        if (depth > 20) return true; // a type inside itself
        const std::uint32_t d = types.data(t);
        if (types.kind(t) == TypeKind::Struct) {
            for (const Field& f : structs[d].fields)
                if (!shows(field_type(t, f), depth + 1)) return false;
            return true;
        }
        for (const EnumCase& c : enums[d].cases)
            for (const Field& f : c.fields)
                if (!shows(field_type(t, f), depth + 1)) return false;
        return true;
    }
    default:
        if (is_set(t)) return shows(types.arg(t), depth + 1);
        for (std::size_t i = 0; i < types.args(t).size(); ++i)
            if (!shows(types.arg(t, i), depth + 1)) return false;
        return true;
    }
}

std::string type_name(const Program& p, const Interner& names, TypeId t) {
    t = p.types.shallow(t);
    const TypeKind kind = p.types.kind(t);
    if (id_of(kind) <= type::LastPlain) return std::string(kPlain[id_of(kind)]);
    const std::string inner = kind == TypeKind::Param || kind == TypeKind::Var ? "" : joined(p, names, t);
    const auto named = [&](SymId name) {
        return std::string(names.text(name)) + (inner.empty() ? "" : '<' + inner + '>');
    };
    switch (kind) {
    case TypeKind::Optional: return '?' + inner;
    case TypeKind::Result: return type_name(p, names, p.types.arg(t, 0)) + " ! " + type_name(p, names, p.types.arg(t, 1));
    case TypeKind::View: return "view " + inner;
    case TypeKind::Inout: return "inout " + inner;
    case TypeKind::Slice: return '[' + inner + ']';
    case TypeKind::Array: return '[' + inner + "; " + std::to_string(p.types.data(t)) + ']';
    case TypeKind::Tuple: return '(' + inner + ')';
    case TypeKind::List: return "List<" + inner + '>';
    case TypeKind::Map:
        if (p.is_set(t)) return "Set<" + type_name(p, names, p.types.arg(t)) + '>';
        return "Map<" + inner + '>';
    case TypeKind::Pool: return "Pool<" + inner + '>';
    case TypeKind::Handle: return "Handle<" + inner + '>';
    case TypeKind::Range: return "a range of " + inner;
    case TypeKind::Struct: return named(p.structs[p.types.data(t)].name);
    case TypeKind::Enum: return named(p.enums[p.types.data(t)].name);
    case TypeKind::Param: return std::string(names.text(p.type_params[p.types.data(t)]));
    case TypeKind::Var:
        switch (p.types.var_kind(t)) {
        case VarKind::Any: return "_";
        case VarKind::Float: return "f64";
        default: return "i64";
        }
    default: return "_";
    }
}

} // namespace gijk
