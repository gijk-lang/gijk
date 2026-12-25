// A whole program after names and types are known. Everything is an index into one of its lists.
#pragma once

#include "core/interner.hpp"
#include "core/source.hpp"
#include "frontend/ast.hpp"
#include "frontend/token.hpp"
#include "sema/c_header.hpp"
#include "sema/types.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace gijk {

inline constexpr std::uint32_t kNoIndex = 0xFFFFFFFF;

// Functions that the compiler knows itself.
enum class Builtin : std::uint8_t {
    Print, Format, Convert,
    New, WithCapacity, Len, Clear, Copy,
    ListAppend, ListTryAppend, ListPop, ListGet, ListSwap,
    MapInsert, MapTryInsert, MapGet, MapGetMut, MapAdd, MapRemove, MapContains,
    TextLines, TextSplit, TextTrim, TextContains, TextAsStr, TextPush, TextTryPush,
    PoolInsert, PoolGet, PoolGetMut, PoolRemove,
    RegionReset,
    RawOf, RawNull, RawIsNull, RawBytes, CText, // rawptr and c_str
    ReadFile, // only for the standard library
};

enum class RefKind : std::uint8_t {
    None,
    Local,    // index into FnDecl::locals
    Function, // index into Program::functions; type arguments in NodeInfo::type_args
    Builtin,  // a Builtin
    Const,    // index into Program::consts
    Module,   // index into Program::modules
    Type,     // a TypeId
    Case,     // index of an enum case; the type of the node says which enum
    Field,    // index of a field of a struct
};

// What the checker found out about one node of a syntax tree.
struct NodeInfo {
    TypeId type = type::None; // of the code as written
    TypeId want = type::None; // the type its context needs; None when nothing changes
    RefKind ref = RefKind::None;
    bool narrowed = false;       // an optional variable that cannot be `none` here
    std::uint32_t index = 0;     // what `ref` says
    std::uint32_t type_args = 0; // index into Program::type_lists; 0 is the empty list
};

struct ConstValue {
    enum class Kind : std::uint8_t { None, Int, Float, Bool, Text } kind = Kind::None;
    bool negative = false; // Int
    bool truth = false;    // Bool
    std::uint64_t magnitude = 0;
    double number = 0;
    std::string text;
};

struct Field {
    SymId name = SymId::Empty;
    TypeId type = type::Error;
    NodeIdx node = kNoNode;
    NodeIdx value = kNoNode; // the default
    bool pub = false;
};

struct StructDecl {
    std::uint32_t module = 0;
    NodeIdx node = kNoNode;
    SymId name = SymId::Empty;
    bool pub = false;
    std::vector<TypeId> params; // Param types
    std::vector<Field> fields;
    std::vector<std::uint32_t> methods; // functions, with and without self
    std::uint32_t drop = kNoIndex;      // fn drop(self: inout T)
    std::string c_type;                 // of a struct from a C header: "struct tm". Its fields have the names in `c_fields`
    std::vector<std::string> c_fields;
};

struct EnumCase {
    SymId name = SymId::Empty;
    NodeIdx node = kNoNode;
    std::vector<Field> fields;
};

struct EnumDecl {
    std::uint32_t module = 0;
    NodeIdx node = kNoNode;
    SymId name = SymId::Empty;
    bool pub = false;
    std::vector<TypeId> params;
    std::vector<EnumCase> cases;
};

struct ConstDecl {
    std::uint32_t module = 0;
    NodeIdx node = kNoNode;
    SymId name = SymId::Empty;
    bool pub = false;
    enum class State : std::uint8_t { New, Busy, Done } state = State::New;
    TypeId type = type::Error;
    ConstValue value;
};

struct Local {
    SymId name = SymId::Empty;
    TypeId type = type::Error;
    Span at;                 // its name
    Span origin;             // what decided its type
    NodeIdx node = kNoNode;  // the Let, Var, Param, For, ... that declares it
    bool changes = false;    // declared with var
    bool is_param = false;
    bool starts_empty = false; // let x: T, without a value
};

struct ParamDecl {
    SymId name = SymId::Empty;
    TypeId type = type::Error;
    NodeIdx node = kNoNode;
    bool inferred = false; // the calls decide the type
    Span decided_at;       // the first call, when inferred
};

struct FnDecl {
    std::uint32_t module = 0;
    NodeIdx node = kNoNode; // Fn
    SymId name = SymId::Empty;
    bool pub = false;
    bool has_self = false;
    std::uint32_t owner = kNoIndex;   // the struct it belongs to
    std::vector<TypeId> type_params;  // those of the owner first
    std::vector<ParamDecl> params;
    TypeId result = type::Void;       // without the error
    TypeId error = type::None;        // of T ! E
    bool infers_params = false, infers_result = false;
    bool was_called = false;
    enum class State : std::uint8_t { New, Busy, Done } state = State::New;
    std::vector<Local> locals; // the parameters first
    std::vector<std::uint32_t> from; // parameters after `from`, as they are written
    bool export_c = false;           // @export_c
    bool trusted = false;            // @trusted
    std::uint32_t header = kNoIndex; // of a C function: index into Program::headers. Its node is only a FnSig
};

struct Declared {
    RefKind kind = RefKind::None; // Function, Const, Module, Type
    std::uint32_t index = 0;      // for Type: into structs or enums
    bool is_enum = false;
    bool pub = false;
    Span at;
};

struct Module {
    FileId file = 0;
    std::string name; // the last part of its path
    bool is_std = false;
    TokenList tokens;
    Ast ast;
    std::unordered_map<SymId, Declared> names;
    std::vector<NodeInfo> info; // one for each node of `ast`
    std::vector<std::uint32_t> headers; // that its `extern` blocks read, indexes into Program::headers
    std::uint32_t header = kNoIndex;    // it stands for this one
};

// A C header. What it declares is a module of its own, written as Gijk code.
struct CImport {
    std::string name;
    std::string folder;
    std::uint32_t module = kNoIndex;
    CHeader info;
    std::unordered_map<SymId, NodeIdx> aliases;   // names of types, and the types
    std::unordered_map<SymId, NodeIdx> functions; // their FnSig
};

// `pub fn f` or a line of an `extern` block: the FnSig.
inline NodeIdx signature_of(const Ast& tree, NodeIdx fn) { return tree.kind(fn) == NodeKind::FnSig ? fn : tree.child(fn, 1); }

struct Program {
    std::vector<Module> modules; // the first one has main; the second one is always known by every file
    std::vector<StructDecl> structs;
    std::vector<EnumDecl> enums;
    std::vector<ConstDecl> consts;
    std::vector<FnDecl> functions;
    std::vector<CImport> headers;
    std::vector<SymId> type_params;
    std::vector<std::vector<TypeId>> type_lists{{}};
    std::uint32_t main = kNoIndex; // index into functions
    std::uint32_t general_error = kNoIndex; // index into structs
    TypeTable types;

    // Fields of a struct type or of one case, with the type arguments filled in.
    TypeId field_type(TypeId owner, const Field& field) {
        const std::uint32_t d = types.data(owner);
        const std::vector<TypeId>& params = types.kind(owner) == TypeKind::Struct ? structs[d].params : enums[d].params;
        const std::vector<TypeId> with(types.args(owner).begin(), types.args(owner).end());
        return types.substitute(field.type, params, with);
    }
    // Plain values copy, everything that owns something else moves.
    bool is_copy(TypeId t);
    // Does it look at a value of someone else? `view T`, `inout T`, `str`, and everything with one of them inside.
    bool borrows(TypeId t) const;
    // An enum without values in its cases is only a number.
    bool is_plain_enum(TypeId t) const {
        t = types.shallow(t);
        if (types.kind(t) != TypeKind::Enum) return false;
        for (const EnumCase& c : enums[types.data(t)].cases)
            if (!c.fields.empty()) return false;
        return true;
    }
    // Can `.copy()` make a second value?
    bool copies(TypeId t, unsigned depth = 0);
    // Can it be printed?
    bool shows(TypeId t, unsigned depth = 0);
    // `Error` of the standard library.
    bool is_general_error(TypeId t) const { return types.kind(t) == TypeKind::Struct && types.data(t) == general_error; }
};

// As it is written in a program: "Map<String, i64>".
std::string type_name(const Program& program, const Interner& names, TypeId t);

} // namespace gijk
