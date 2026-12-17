# Gijk Language Specification (SPEC v0.2 + v0.3.1 Hardware Reservations)

## 1. Lexical & Block Structure
- **File Extension:** `*.gijk` | **Manifest:** `gijk.toml`
- **Comments:** Line `// ...` and nested block `/* ... */`.
- **Dual-Block Delimiters:** Blocks open with `{` and close with `}`, OR open with `:` followed by an indented newline (`Indent`) and close on `Dedent`. Mixing `:` and `{ }` in the same block is a syntax error.
- **Entry Point:** Every executable program defines `pub fn main()`. Top-level files contain declarations only.

## 2. Primitive & Safety Types
- **Numerics:** `i8`, `i16`, `i32`, `i64`, `isize`, `u8`, `u16`, `u32`, `u64`, `usize`, `f32`, `f64`, `bool`, `void`, `str`
- **C Interop:** `rawptr`, `c_str`, `c_int`
- **SIMD:** `vec<N, T>`
- **Second-Class Borrows:** `view T`, `inout T`, slices `[T]`
- **Handles, Optionals & Errors:** `Handle<T, r>`, unboxed `?T`, error union `T ! E`

## 3. Keywords & Attributes
- **Core Keywords:** `fn`, `struct`, `enum`, `union`, `contract`, `let`, `var`, `region`, `using`, `view`, `inout`, `parallel`, `comptime`, `return`, `if`, `else`, `match`, `for`, `in`, `while`, `try`, `catch`, `null`, `true`, `false`, `extern`, `import`, `pub`
- **Reserved Hardware Keywords (v0.3.1):** `asm`
- **Core Attributes:** `@baremetal`, `@unique`, `@export_c`, `@export_js`, `@ffi_safe`, `@c_import("...")`, `@packed`, `@align(N)`
- **Reserved Hardware Attributes (v0.3.1):** `@naked`, `@interrupt`, `@pinned`, `@constant_time`, `@reg("...")`, `@receipt(...)`, `@superopt(...)`

## 4. The 5 Compile-Time Escape Rules
1. **Non-Storable Reference Rule:** Structs, unions, and collections cannot store `view` or `inout` fields.
2. **Outward Depth Rule:** Values, slices, or handles bound to a region at depth `D_src` cannot escape to `D_dst < D_src`.
3. **Exclusive Law of Aliasing:** At any call site, if an argument is `inout x`, no other argument may overlap with root variable `x` (`noalias` guarantee).
4. **Freeze-on-Borrow Rule:** While `x` is borrowed (or any `Handle<T, r>` is active), `x` (or `region r`) cannot be reassigned, moved, or `.reset()`.
5. **Region-Bound Handle Rule:** `Handle<T, r>` inherits lexical depth `D(r)` and cannot outlive `region r`.

## 5. Core EBNF Grammar
```ebnf
Program         := { TopDecl } ;
TopDecl         := [ "pub" ] { Attribute } ( FnDecl | StructDecl | EnumDecl | ContractDecl | ExternDecl | ImportDecl ) ;
Attribute       := "@" Ident [ "(" ExprList ")" ] ;
ImportDecl      := "import" Ident { "." Ident } ;

StructDecl      := "struct" Ident [ GenericParams ] BlockStart { FieldDecl } BlockEnd ;
FieldDecl       := Ident ":" Type [ "=" Expr ] ;
ContractDecl    := "contract" Ident "<" Ident ">" BlockStart { FnSig } BlockEnd ;

ExternDecl      := "extern" StringLit ( FnSig | BlockStart { FnSig } BlockEnd ) ;
FnDecl          := [ "comptime" ] FnSig Block ;
FnSig           := "fn" Ident [ GenericParams ] "(" [ ParamList ] ")" [ "->" Type ] [ "!" EffectList ] ;
ParamList       := Param { "," Param } ;
Param           := [ "comptime" ] Ident [ ":" [ "view" | "inout" ] Type ] ;
EffectList      := Ident { "," Ident } ;

Type            := [ "?" ] BaseType [ "!" Type ] ;
BaseType        := Ident [ "<" TypeArgList ">" ] | "[" Type "]" | "view" Type | "inout" Type ;

Block           := BlockStart { Stmt } BlockEnd ;
BlockStart      := "{" | ( ":" Newline Indent ) ;
BlockEnd        := "}" | Dedent ;

Stmt            := VarDecl | RegionStmt | ParallelStmt | IfStmt | MatchStmt | ForStmt | WhileStmt | ReturnStmt | AssignOrExpr ;
VarDecl         := [ "@unique" ] ( "let" | "var" ) Ident [ ":" Type ] "=" Expr ;
RegionStmt      := "region" Ident Block ;
ParallelStmt    := "parallel" Block ;
ReturnStmt      := "return" [ Expr ] ;
IfStmt          := "if" Expr Block [ "else" ( IfStmt | Block ) ] ;
ForStmt         := "for" Ident "in" Expr Block ;

Expr            := BinaryExpr [ "using" Expr ] [ "??" Expr ] ;
PostfixExpr     := Primary { CallSuffix | IndexOrSlice | FieldAccess } ;
IndexOrSlice    := "[" Expr [ ".." Expr ] "]" ;
StructLit       := [ Ident ] ".{" [ FieldInitList ] "}" | Ident "{" [ FieldInitList ] "}" ;
CallArg         := [ "view" | "inout" ] Expr ;
ClosureExpr     := "|" [ ParamList ] "|" ( Expr | Block ) ;
InterpString    := '"' { Char | "{" Expr "}" } '"' ;
```
