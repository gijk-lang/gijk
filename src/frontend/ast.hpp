// The syntax tree of one file, stored flat: a node is an index, and each property has its own array.
#pragma once

#include "core/interner.hpp"
#include "core/source.hpp"
#include "frontend/token.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gijk {

using NodeIdx = std::uint32_t;
inline constexpr NodeIdx kNoNode = 0; // stands for an optional child that is not there

// After each kind: its children in order. "?" may be kNoNode, "*" is any number, "+" is at least one.
// `data` holds a SymId for Name, and a Tok for Unary, Binary, Assign and Literal.
enum class NodeKind : std::uint8_t {
    None,
    Error, // code that was already reported

    File,       // declaration*
    Import,     // Path
    Fn,         // Attributes FnSig Block                      flags: Pub, Comptime
    Struct,     // Attributes Name Generics Members            flags: Pub
    Enum,       // Attributes Name Generics Cases              flags: Pub
    Contract,   // Attributes Name Generics Signatures         flags: Pub
    Extern,     // Attributes Text (FnSig | Signatures) Block? flags: Pub
    Const,      // Attributes Name type? value                 flags: Pub
    Attributes, // Attribute*
    Attribute,  // Name argument*                              flags: Parens
    FnSig,      // Name Generics Params type? From? With?
    Generics,   // GenericParam*
    GenericParam, // Name Path*, or with Comptime: Name type
    Params,     // Param*
    Param,      // Name type?                                  flags: Comptime
    From,       // Name+
    With,       // Path+
    Members,    // (Field | Fn)+
    Field,      // Name type value?                            flags: Pub
    Cases,      // Case+
    Case,       // Name Param*
    Signatures, // FnSig+

    Name,
    Path, // Name+

    OptionalType, // type
    ErrorType,    // type error
    ViewType,     // type
    InoutType,    // type
    AnyType,      // Path
    SliceType,    // type
    ArrayType,    // type length
    TupleType,    // type+
    FnType,       // Types type? With?
    Types,        // type*
    NamedType,    // Path TypeArgs?
    TypeArgs,     // (type | Number)+

    Block,       // statement+
    Let,         // Names type? value?
    Var,         // Names type? value?
    Names,       // Name+                                      flags: Parens
    Region,      // Name Block
    Parallel,    // Block
    ParallelFor, // Names value Block
    If,          // condition Block (If | Block)?
    While,       // condition Block
    For,         // Names value Block
    Match,       // value Arm+                                 also an expression
    Arm,         // Patterns guard? (expression | Block)
    Patterns,    // (literal | CasePattern)+
    CasePattern, // Path Names?                                "_", a name to bind, or an enum case
    Return,      // value?                                     also after ??
    Break,
    Continue,
    Assign, // target value
    // An expression can stand alone as a statement; it has no node of its own for that.

    Using,     // value region
    Coalesce,  // value (value | Return | Break | Continue)
    Catch,     // value Name? (expression | Block)
    Range,     // from? to?
    Binary,    // left right
    Unary,     // value
    Generic,   // value TypeArgs
    Call,      // value argument*
    NamedArg,  // Name value
    Index,     // value index
    Member,    // value Name
    StructValue, // type? Init*
    Init,      // Name value
    Paren,     // argument
    Tuple,     // argument+
    Array,     // argument*
    Closure,   // Params (expression | Block)
    Number,
    Literal,   // true, false, none
    RawText,
    Text,      // TextPart (value TextPart)*
    TextPart,  // with its quotes and braces
};

namespace flag {
inline constexpr std::uint8_t Pub = 1;
inline constexpr std::uint8_t Comptime = 2;
inline constexpr std::uint8_t Parens = 4;
} // namespace flag

class Ast {
public:
    FileId file = 0;
    NodeIdx root = kNoNode;

    NodeIdx add(NodeKind kind, std::uint32_t start, std::uint32_t end, std::uint32_t data, std::uint8_t flags,
                std::span<const NodeIdx> children) {
        const auto index = static_cast<NodeIdx>(kinds_.size());
        kinds_.push_back(kind);
        flags_.push_back(flags);
        data_.push_back(data);
        starts_.push_back(start);
        ends_.push_back(end);
        first_child_.push_back(static_cast<std::uint32_t>(children_.size()));
        child_count_.push_back(static_cast<std::uint32_t>(children.size()));
        children_.insert(children_.end(), children.begin(), children.end());
        return index;
    }

    std::size_t size() const { return kinds_.size(); }
    NodeKind kind(NodeIdx n) const { return kinds_[n]; }
    bool has(NodeIdx n, std::uint8_t f) const { return (flags_[n] & f) != 0; }
    std::uint8_t flags(NodeIdx n) const { return flags_[n]; }
    std::uint32_t data(NodeIdx n) const { return data_[n]; }
    SymId name(NodeIdx n) const { return static_cast<SymId>(data_[n]); }
    Tok op(NodeIdx n) const { return static_cast<Tok>(data_[n]); }
    Span span(NodeIdx n) const { return {file, starts_[n], ends_[n]}; }
    std::span<const NodeIdx> children(NodeIdx n) const {
        return std::span(children_).subspan(first_child_[n], child_count_[n]);
    }
    NodeIdx child(NodeIdx n, std::size_t i) const { return children(n)[i]; }

    void reserve(std::size_t nodes) {
        kinds_.reserve(nodes);
        flags_.reserve(nodes);
        data_.reserve(nodes);
        starts_.reserve(nodes);
        ends_.reserve(nodes);
        first_child_.reserve(nodes);
        child_count_.reserve(nodes);
        children_.reserve(nodes);
    }

private:
    std::vector<NodeKind> kinds_;
    std::vector<std::uint8_t> flags_;
    std::vector<std::uint32_t> data_;
    std::vector<std::uint32_t> starts_;
    std::vector<std::uint32_t> ends_;
    std::vector<std::uint32_t> first_child_;
    std::vector<std::uint32_t> child_count_;
    std::vector<NodeIdx> children_;
};

std::string_view kind_name(NodeKind kind);

// "+" for Tok::Plus. Only for the operators of Binary, Assign and Unary that are symbols, and for "and" and "or".
std::string_view operator_text(Tok op);

// The tree as text, such as "(Binary + (Name a) (Number 1))". For tests and debugging.
std::string dump(const Ast& ast, std::string_view text, NodeIdx node);

// Same tree, whatever the layout. Both files must have been read with the same Interner.
bool same_tree(const Ast& a, std::string_view a_text, const Ast& b, std::string_view b_text);

} // namespace gijk
