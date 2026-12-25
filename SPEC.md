# Gijk Language Specification: SPEC v0.4.1

This file is Part 3 of the Gijk Master Plan v9.1 (24 December 2026). `DECISIONS.md` lists the places where this file is
newer than the plan. Everywhere else the plan wins.

## 3.1 Grammar

This grammar is complete. `tools/gijk_parse.py` implements it, and every code block in this document parses with it.

```text
Program      := { ImportDecl | TopDecl }
ImportDecl   := "import" Path NL
TopDecl      := { Attribute } [ "pub" ] ( FnDecl | StructDecl | EnumDecl | ContractDecl | ExternDecl | LetDecl )
Attribute    := "@" Ident [ "(" [ Args ] ")" ] [ NL ]

FnDecl       := [ "comptime" ] FnSig Block
FnSig        := "fn" Ident [ Generics ] "(" [ Params ] ")" [ "->" Type ]
                [ "from" Ident { "," Ident } ] [ "with" Path { "," Path } ]
Params       := Param { "," Param }            Param := [ "comptime" ] Ident [ ":" Type ]
Generics     := "<" GParam { "," GParam } ">"  GParam := Ident [ ":" Path { "+" Path } ] | "comptime" Ident ":" Type
StructDecl   := "struct" Ident [ Generics ] BlockOf( Field | [ "pub" ] FnDecl )
Field        := [ "pub" ] Ident ":" Type [ "=" Expr ] NL
EnumDecl     := "enum" Ident [ Generics ] BlockOf( Ident [ "(" Ident ":" Type { "," Ident ":" Type } ")" ] NL )
ContractDecl := "contract" Ident [ Generics ] BlockOf( FnSig NL )
ExternDecl   := "extern" String ( FnSig NL | FnSig Block | BlockOf( FnSig NL ) )
LetDecl      := "let" Ident [ ":" Type ] "=" Expr NL            // a constant, computed at compile time

Type         := [ "?" ] BaseType [ "!" Type ]
BaseType     := ( "view" | "inout" ) BaseType | "any" Path | "[" Type [ ";" Expr ] "]" | "(" Type { "," Type } ")"
              | "fn" "(" [ Type { "," Type } ] ")" [ "->" Type ] [ "with" Path { "," Path } ] | Path [ TypeArgs ]
TypeArgs     := "<" ( Type | Number ) { "," ( Type | Number ) } ">"

Block        := BlockOf( Stmt )
BlockOf(x)   := ":" NL INDENT x { x } DEDENT  |  "{" x { x } "}"

Stmt         := ( "let" | "var" ) Names [ ":" Type ] [ "=" Expr ] NL
              | "region" Ident Block
              | "parallel" Block  |  "parallel" "for" Names "in" Expr Block
              | "if" Expr Block { "else" "if" Expr Block } [ "else" Block ]
              | "while" Expr Block  |  "for" Names "in" Expr Block  |  Match
              | "return" [ Expr ] NL  |  "break" NL  |  "continue" NL
              | Expr [ AssignOp Expr ] NL
Names        := Ident | "(" Ident { "," Ident } ")"
Match        := "match" Expr BlockOf( Pattern { "," Pattern } [ "if" Expr ] ( "->" Expr NL | Block ) )
Pattern      := "_" | Number | String | "true" | "false" | "none" | Path [ "(" Ident { "," Ident } ")" ]

Expr         := Or [ "using" Or ] { "??" ( Or | Jump ) | "catch" [ "|" Ident "|" ] ( Expr | Block ) } [ "using" Or ]
Jump         := "return" [ Expr ] | "break" | "continue"
  binary, loosest first:  or · and · == != < <= > >= (never chained) · | · ^ · & · << >> · .. · + - +% -% · * / % *%
Unary        := ( "-" | "not" | "~" | "try" | "view" | "inout" | "comptime" ) Unary | Postfix
Postfix      := Primary { TypeArgs | "(" [ Args ] ")" | "[" Index "]" | "." Ident | ".{" [ Inits ] "}" }
Index        := Expr | [ Expr ] ".." [ Expr ]
Primary      := Literal | Ident | "(" Args ")" | "[" [ Args ] "]" | ".{" [ Inits ] "}" | Closure | Match
Closure      := "|" [ Params ] "|" ( Expr | Block )
Args         := [ Ident "=" ] Expr { "," [ Ident "=" ] Expr }      Inits := Ident ":" Expr { "," Ident ":" Expr }
```

**Reserved words (35):** `fn struct enum contract let var region using view inout parallel comptime return if else match for in while break continue try catch and or not extern import pub from with any true false none`

## 3.2 Lexical rules that keep the grammar simple

- A newline ends a statement, unless a `(`, `[` or `.{` is open, the line ends with an operator or comma, or the next line starts with `.`.
- `:` blocks use spaces, never tabs. Inside `( )`, `[ ]` or `{ }`, only `{ }` blocks are allowed. One file uses one style, but `{ }` after `catch` and in closures is allowed in both; `gijk fmt` writes `:` blocks.
- `<` with no space before it opens type arguments: `List<f32>`. A comparison has spaces: `a < b`. This removes C++'s template ambiguity.
- `{expr}` inside `"..."` inserts a value, `{{` and `}}` are plain braces, and `r"..."` is raw text. The codes in `"..."` are `\n`, `\t`, `\r`, `\0`, `\"` and `\\`; any other `\` is an error.
- Enum cases start with a capital letter, and names bound by a pattern start with a small one. The compiler enforces this, so a typo in a case name is an error.
- `not` before a comparison needs `( )`: `not (a == b)` or `(not a) == b`. Without them it is an error, because Python reads `not a == b` in another way than the grammar does.
- Comments are `// line` and nested `/* block */`.

## 3.3 Attributes

| Group | Attributes |
| :--- | :--- |
| Boundary | `@export_c`, `@export_js`, `@c_import("header.h")`, `@c_import("header.h", sandbox = "name")`, `@ffi_safe`, `@trusted` |
| Layout | `@packed`, `@align(N)` |
| Limits | `@without(effects)`, `@baremetal` |
| Tests | `@test` |
| Hardware | `@entry(stack = N)`, `@interrupt`, `@cpu("name")`, `@constant_time`, `@receipt(...)` |

An unknown attribute is an error. A package cannot define new ones. Attributes stand on normal functions and other
top-level declarations, not on functions inside a struct. A struct function that needs one, such as `@receipt`, calls a normal
function that has it.

## 3.4 Types

| Kind | Types |
| :--- | :--- |
| Numbers | `i8` to `i64`, `isize`, `u8` to `u64`, `usize`, `f32`, `f64` |
| Other plain types | `bool`, `void`, `vec<N, T>`, `[T; N]`, tuples, `Handle<T>` |
| Text | `str` is a borrowed UTF-8 view. `String` owns its text. A literal becomes a `String` without allocating. |
| Borrowed | `view T`, `inout T`, slices `view [T]` and `inout [T]` |
| Containers | `List<T>`, `Map<K, V>`, `Set<T>`, `Pool<T>`, `Region`, `StackRegion<N>` |
| Optional and error | `?T`, `T ! E` |
| Run-time dispatch | `any Contract` |
| C only | `rawptr`, `c_int`, `c_str`; for sandboxed libraries `Sandbox`, `BoxPtr`, `Unchecked<T>` from `std.sandbox` |

### `Error`, the general error type

`Error` is a struct of the standard library with one field, `message: String`. No keyword or grammar belongs to it.

- In a function that returns `T ! Error`, `try` may pass on every other error type. The same holds for `return` with a value of
  a type that some function names after `!`.
- Going up, the error becomes text: `FileError.NotFound(path: "a.txt")` is then the message, and the old value ends.
- It never goes the other way: an `Error` does not turn back into a `FileError`.
- It is meant for `main` and for scripts. A library names its own error type, so that callers can tell its errors apart.

An error that leaves `main` is shown as `error: ` and its text, and the program ends with exit code 1. A stop, such as a bad
index, ends it with exit code 101.

```gijk
import std.fs
import std.json

pub fn main() -> void ! Error:
    let text = try fs.read_text("orders.json")
    let orders = try json.parse<List<Order>>(text)
    print("{orders.len} orders")
```

### `from`: where a result gets its memory

`from` names the parameters that a result looks at or takes its memory from. The caller trusts it, so the function is checked against it. It can be left out when there is only one possible answer:

- A result that looks at something, such as `str` or `view T`, comes from the only `view`, `str` or `inout` parameter.
- A result that owns its memory comes from the only parameter that can give it some, when that one is passed by value: `fn person(name: String) -> Person`. Numbers and views do not count, because they give no memory.

In every other case it is written, `-> Person from first, last`, when the result does hold one of them. The result is usable while everything after `from` is there. The second rule differs from section 2.5 of the plan, which always asks for `from`; see DECISIONS.md.

## 3.5 Core library contracts

```gijk
pub contract Eq<T>:
    fn eq(self: view T, other: view T) -> bool

pub contract Hash<T>:
    fn hash(self: view T, h: inout Hasher)

pub contract Ord<T>:
    fn cmp(self: view T, other: view T) -> Ordering

pub contract Drop<T>:
    fn drop(self: inout T)
```

| Type | Methods | Behaviour |
| :--- | :--- | :--- |
| all containers | `new()`, `with_capacity(n)`, `len`, `clear()`, `copy()` | Heap by default, `using r` for a region. Capacity doubles. |
| `List<T>` | `append`, `try_append`, `pop -> ?T`, `get(i) -> ?view T`, `xs[i]`, `xs[a..b]`, `split_at(i)`, `swap(i, j)`, `with_two(i, j, closure)`, `retain(closure)`, `sort()`, `sort_by(closure)`, `reverse()`, `find(x) -> ?usize`, `contains(x)`, `join(text)` | `xs[i]` stops on a bad index; `get` returns `none`. Sorting keeps the order of equal items. `join` is for lists of text. |
| `Map<K, V>` | `insert -> ?V`, `try_insert`, `get -> ?view V`, `get_mut -> ?inout V`, `add(key, n)`, `remove -> ?V`, `contains` | `add` starts a missing number at 0 and copies the key only when it is new. Open addressing, no order, seeded SipHash-1-3 against hash flooding. `Map<K, V, FastHash>` for trusted keys. |
| `Set<T>` | `insert(x) -> bool`, `remove(x) -> bool`, `contains(x)`, `union(other)`, `common(other)`, `without(other)` | Holds each item once, in no order. `insert` returns `false` when the item was there. The last three return a new set. |
| `String` | `push`, `try_push`, `as_str`, `lines`, `split`, `contains`, `trim`, `find(part) -> ?usize`, `starts_with`, `ends_with`, `replace(old, new)`, `upper`, `lower`, `parse<N>() -> N ! NumberError` | Always valid UTF-8; `len` counts bytes. `parse` turns text into any number type. |
| `Pool<T>` | `insert -> Handle<T>`, `get(h) -> ?view T`, `get_mut(h) -> ?inout T`, `remove(h) -> ?T` | Generations start at 1; 0 means `none` |

A float has `fixed(n) -> String`, which shows `n` digits after the point: `3.14159.fixed(2)` is `3.14`.

`f32` and `f64` have no `Eq` or `Hash`, so they cannot be map keys. Every method that returns a borrow or an item ends with `from self`. In a bump region, growing leaves the old buffer in place until the region is reset.

Input is ordinary library code, for first programs and for real tools alike. Bad input never stops the program by itself: every failure is an error that the caller can handle with `catch`. `parse` ignores spaces at both ends, and a text that is no number, or a number too large for the type, is an error and never a guess.

| Function | Result |
| :--- | :--- |
| `io.ask(question)` | `String ! InputError`: shows the question and returns the line the user types |
| `io.read_line()` | `?String ! InputError`: the next line of input, or `none` at the end. Reads piped data of any size line by line. |
| `process.args()` | `List<String>`: the words after the program's name on the command line. Bytes that are not valid text become `�`. |

```gijk
import std.io
import std.process

pub fn main() -> void ! Error:
    let name = try io.ask("Your name: ")
    let answer = try io.ask("Your birth year: ")
    let year = try answer.parse<i64>()
    print("Hello {name}, you turn {2026 - year} this year.")
    for word in process.args():
        print("You also wrote {word}")
```

### Everyday modules

All of these are library functions. A failure that can happen in normal use is an error, never a stop.

| Module | Functions |
| :--- | :--- |
| `std.fs` | `read_text`, `write_text(path, text)`, `append_text(path, text)`, `exists`, `remove`, `make_dir`, `list_dir`, `glob` |
| `std.time` | `now() -> DateTime` is the date and time in UTC. `seconds()` measures how long something takes. `sleep(seconds)` waits. |
| `std.random` | `between(a, b)` includes both ends. `float()`, `pick(xs) -> ?view T`, `shuffle(inout xs)`. `Random.seeded(n)` gives the same numbers every time. |
| `std.process` | `args()`, `env(name) -> ?String`, `run(program, args) -> Output ! ProcessError` |
| `std.test` | `is_true(x)`, `equal(got, want)`, `near(got, want, distance)` for floats |

`write_text` replaces a file and `append_text` adds to its end. `remove` deletes a file or an empty folder, never a full one. `run` starts a program directly, without a shell, so a text from a user can never become a command.

A test is a function with `@test`, in any file. `gijk test` runs them all and shows the line and both values when one fails. Normal builds leave tests out.

```gijk
import std.fs
import std.random
import std.test

fn tidy_names(text: str) -> String:
    var names = List<String>.new()
    for line in text.lines():
        names.append(line.trim().lower())
    names.sort()
    return names.join(", ")

@test
fn sorts_names():
    test.equal(tidy_names("Zoe\n Ali "), "ali, zoe")

pub fn main() -> void ! Error:
    let names = tidy_names(try fs.read_text("names.txt"))
    try fs.write_text("tidy.txt", names)
    let price = 10.0 / 3.0
    print("Saved. Price {price.fixed(2)}, lucky number {random.between(1, 100)}")
```

### Changing lists safely

Three `List<T>` methods cover common cases that Rules 3 and 4 would otherwise make awkward:

```gijk
fn tidy(orders: inout List<Order>):
    orders.swap(0, 1)
    orders.with_two(0, 1, |a: inout Order, b: inout Order| {
        a.cents += b.cents
        b.cents = 0
    })
    orders.retain(|o| o.cents > 0)
```

`swap` exchanges two items. `with_two` lets you change two items together, and stops the program if both indexes are the same. `retain` keeps only the items for which the closure returns `true`, in their old order. `swap` and `with_two` stop the program on a bad index. None of the three changes the memory rules.

## 3.6 Reference program (`examples/showcase.gijk`)

```gijk
import std.io
import std.json

pub struct Order:
    id: u64
    customer: String
    cents: i64

pub enum LoadError:
    Missing(path: String)
    BadJson(line: u32)

// Types of a private function come from its calls in this file.
fn big_spenders(orders, limit):
    return orders.filter(|o| o.cents > limit).map(|o| o.customer.copy()).collect()

fn load(path: str) -> List<Order> ! LoadError with IO.File, Alloc:
    let text = io.read_file(path) catch:
        return LoadError.Missing(path.copy())
    return json.parse<List<Order>>(text) catch |e|:
        return LoadError.BadJson(e.line)

// Borrowing from an argument is written once, in the signature.
pub fn cheapest(orders: view List<Order>) -> ?view Order from orders:
    var best: ?usize = none
    for i in 0..orders.len:
        if best == none or orders[i].cents < orders[best ?? 0].cents:
            best = i
    let index = best ?? return none
    return view orders[index]

pub fn main() -> void ! LoadError:
    let orders = try load("orders.json")
    for name in big_spenders(orders, 10_000):
        print("{name}")
    match cheapest(orders):
        none -> print("no orders")
        order -> print("cheapest: {order.customer} at {order.cents}")

// The same loop with a promise about its machine code.
@receipt(simd_width = 256)
pub fn scale(samples: inout [f32], gain: f32):
    for i in 0..samples.len:
        samples[i] *= gain
```
