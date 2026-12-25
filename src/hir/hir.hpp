// The program in small, explicit steps: every move, copy, drop and check is written down.
//
// Values are trees of expressions without hidden effects. Whatever must happen in a certain order is a statement
// of its own. Generic functions keep their type parameters; the C emitter fills them in.
#pragma once

#include "core/diag.hpp"
#include "core/interner.hpp"
#include "sema/program.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace gijk::hir {

using ExprIdx = std::uint32_t;
using StmtIdx = std::uint32_t;
using BlockIdx = std::uint32_t;
inline constexpr std::uint32_t kNone = 0; // the first expression, statement and block stand for "not there"

enum class Op : std::uint8_t {
    None,
    Unit, // no value

    // Constants
    Int,   // number: magnitude, index: 1 when negative
    Float, // number: the bits of a double
    Bool,  // index
    Text,  // index into Function::texts. The type is str or String
    Empty, // `none`

    // Places. They say where something is, not what to do with it.
    Local,     // index
    Field,     // a: struct, index: field
    Part,      // a: tuple, index: item
    CasePart,  // a: enum, index: case, b: field (a plain number)
    SomeValue, // a: optional that has a value
    OkValue,   // a: result
    ErrValue,  // a: result
    Deref,     // a: a value of type view or inout
    Index,     // a: list, array or slice, b: usize. Checked unless index is 1
    MapKey,    // a: map, b: usize
    MapValue,  // a: map, b: usize

    // What to do with a place `a`
    Copy, Move, View, Inout,
    AsStr,   // a String as str
    AsSlice, // a list or an array as view [T] or inout [T]

    // New values. The parts are in args.
    Struct, Case, Tuple, Array, List, // Case: index. List: a is a region or None
    Some, Ok, Err,                    // a

    Neg, BitNot, Not, // a. Neg is checked for whole numbers
    Binary,           // a, b, tok. + - * / % << >> are checked for whole numbers, the operators with % wrap
    TextCompare,      // a, b, tok
    Convert,          // a, checked
    And, Or,          // a, b. b runs only when it is needed
    OrElse,           // a: place of an optional, b: used when there is no value. Both are plain values

    IsSome, IsOk, // a: place
    IsCase,       // a: place, index

    Cut,      // a: str or slice, b: start or None, c: end or None. Checked
    SliceLen, // a: slice
    Call,     // index: function, type_args, args
    Builtin,  // index, args. For new values, a is a region or None
    Show,     // Writes b as text. a: inout String, or None for the screen
    NextPiece, // a: place of the pieces, index: the local that gets the next one. Gives false at the end
};

struct Expr {
    Op op = Op::None;
    Tok tok = Tok::Eof;
    TypeId type = type::None;
    std::uint32_t a = 0, b = 0, c = 0;
    std::uint32_t index = 0;
    std::uint32_t type_args = 0; // index into Program::type_lists
    std::uint32_t first = 0, count = 0; // args
    std::uint64_t number = 0;
    Span span;
};

enum class StmtKind : std::uint8_t {
    None,
    Declare,  // local, without a value yet
    Init,     // local = a
    Assign,   // a: place, b: value, drop: what happens to the old value
    Eval,     // a
    If,       // a, then, other
    Loop,     // then, until a Break
    Count,    // local goes from a to b, then
    Break,
    Continue,
    Return,   // a or None. `then` holds the drops that run after a
    Drop,     // local, drop. For an `inout` parameter: the value of the caller's variable
    Scope,    // then; Leave jumps behind it. label
    Leave,    // label
    Never,    // cannot be reached
};

enum class DropKind : std::uint8_t {
    Unknown, // before moves are checked
    Never,   // there is no value any more, or it needs nothing
    Always,
    IfLive, // some paths moved it. The local has a flag
};

struct Stmt {
    StmtKind kind = StmtKind::None;
    DropKind drop = DropKind::Unknown;
    std::uint32_t local = 0;
    ExprIdx a = 0, b = 0;
    BlockIdx then = 0, other = 0;
    std::uint32_t label = 0;
    Span span;
};

struct LocalVar {
    std::string name;
    TypeId type = type::None;
    Span at;
    bool hidden = false;   // made by the compiler
    bool tracked = true;   // false: its parts are taken out by hand
    bool set_once = false; // let x: T
    bool changes = false;  // declared with var
    bool is_param = false;
    bool is_inout = false; // its type is `inout T`
    bool flag = false; // needs a flag that says if it still has its value
};

struct Function {
    std::uint32_t decl = 0; // index into Program::functions
    std::vector<LocalVar> locals;
    std::vector<Expr> exprs{{}};
    std::vector<ExprIdx> args;
    std::vector<Stmt> stmts{{}};
    std::vector<std::vector<StmtIdx>> blocks{{}};
    std::vector<std::string> texts;
    BlockIdx body = 0;

    // `*p` for an `inout` parameter p: gives p, otherwise kNoIndex.
    std::uint32_t caller_variable(ExprIdx e) const {
        const Expr& x = exprs[e];
        if (x.op != Op::Deref || exprs[x.a].op != Op::Copy || exprs[exprs[x.a].a].op != Op::Local) return kNoIndex;
        const LocalVar& l = locals[exprs[exprs[x.a].a].index];
        return l.is_param && l.is_inout ? exprs[exprs[x.a].a].index : kNoIndex;
    }
    std::span<const ExprIdx> args_of(const Expr& e) const { return std::span(args).subspan(e.first, e.count); }
};

// One function for each in Program::functions, in the same order. The program must have no errors.
std::vector<Function> lower(Program& program, const SourceManager& sources, const Interner& names);

// Follows every variable through all paths, reports wrong uses, and decides every drop.
void check_moves(Program& program, const Interner& names, std::vector<Function>& functions, DiagnosticEngine& diag);

// For `gijk check --dump-hir` and tests.
std::string dump(const Program& program, const Interner& names, const Function& f);

} // namespace gijk::hir
