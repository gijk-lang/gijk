# Decisions

Choices that the Gijk Master Plan v9.1 did not settle. The plan wins where they differ. Its text of 25 December 2026, after Phase 4,
has taken in the decisions of Phases 1 to 4 that say "newer than plan v9.1".

## Step 1.1: Foundation

| Decision | Reason |
| :--- | :--- |
| All message texts live in `src/core/messages.hpp`, not next to the code that reports them. | A test can only scan every message if they are in one place. |
| `msg("E0302")` is looked up while the compiler is built. | A wrong code does not compile, so a user never sees one. |
| Each message has a stage (1, 2 or 3). Messages of stages 1 **and** 2 may not use stage 3 words. | Section 2.2 asks this for stage 1; the project instructions keep stage 3 out of error messages in general. |
| Messages may not use compiler words such as "token" or "identifier". | A Python user should not have to look them up. |
| `$F` in a help text shows the source line after the fixes. | Section 2.2 asks for the fixed line when it is known. |
| A column counts Unicode characters. JSON also gives byte offsets. | `9:31` matches what editors show. Tools need exact bytes. |
| A tab is shown as 4 spaces. Control and text-reordering characters are shown as `�`. | Hidden characters must not change what a reader sees. |
| Lines wider than 100 columns are shown as a window with `...`. Two marks too far apart get a row each. | Both marks stay visible. |
| A span over several lines is marked on its first line only. | Simple, and enough until a message needs more. |
| `SymId` is an `enum class` over `uint32_t`. | It cannot be mixed up with other indexes. |
| Running out of memory stops the compiler. | There are no exceptions, and no useful way to go on. |
| Tests use a small header, `tests/check.hpp`, instead of a test library. | Nothing to download, on three systems. |
| `GIJK_ENABLE_LIBCLANG=ON` stops with a message until step 4.2. | An option that silently does nothing would mislead. |

## Step 1.2: Lexer

Decided by the maintainer on 24 December 2026, and newer than plan v9.1. `SPEC.md` has the new text.

- **One block style per file.** `{ }` after `catch` and in closures is still allowed in a `:` file, because a closure in
  `( )` can only use `{ }`. The examples of SPEC 3.6 are written with `:`, as in the plan of 24 December 2026, 19:16 UTC. The
  maintainer left this choice to Claude.
- **Line breaks inside `.{ }` are ignored**, as in `( )` and `[ ]`, so a struct value can be written over several lines.

Choices where the SPEC says nothing:

| Decision | Reason |
| :--- | :--- |
| Names use a to z, A to Z, digits and `_`. | The SPEC does not define `Ident`. The reference parser allowed other letters, but not at the start of a name. |
| Tabs are allowed only in text and comments, also in `{ }` files. | One rule instead of two. The reference parser already rejected them. |
| A text ends on the line where it starts, and so does a `{value}` in it. Raw text `r"..."` may span lines. | A missing quote is then found on its own line. |
| A text accepts any character after `\`. | The SPEC does not list the escapes. This must be settled before step 2.1, which needs the value of a text. |
| Comments never change the indentation, wherever they stand. | A comment should not break a program. |
| A wrong number, such as `12abc`, is one error in the lexer. | The parser would only say that something is missing between `12` and `abc`. |

`tools/gijk_parse.py` differed from the SPEC, so it was corrected:

- Every operator at the end of a line continues it. `/=`, `%=`, `<`, `>`, `>>` and others were missing.
- `<` compares only with a space before it. `f()<2` was accepted.
- `"{ name }"` with spaces, and a text inside a value inside a text, were rejected or read wrongly.
- `>>=` is an assignment, and a comment before a line that starts with `.` is skipped in `{ }` blocks too.
- It follows the two decisions above.

## Step 1.3: Parser

| Decision | Reason |
| :--- | :--- |
| The tree keeps a node for every pair of `( )` around one value. | `gijk fmt` must write them back. |
| `1,000` is the limit for nested code **and** for the height of the tree, so `a + a + ...` counts too. | Later steps walk the tree by recursion and get the same safety. |
| Operators wait on a list, not on the stack. | Ten levels of precedence would otherwise need ten calls for each `(`. |
| Words from other languages (`def`, `elif`, `class`, `&&`, `!x`, ...) get their own message, with the Gijk word. | Most early mistakes of Python and C users are of this kind. |
| A missing `:` after `if x`, `fn f()` and similar lines is reported once, and the indented lines are still read. | One mistake gives one message. |
| After an error the parser goes on at the next statement. A line where the lexer already found a mistake gets no second message. | One run shows several errors, without noise. |
| Codes E0101 to E0126 belong to the parser. | The lexer has E0001 to E0099. |

These follow from the grammar, and may surprise:

- In a list of parameters, `fn(A) with IO, b: T` reads `b` as a second effect. Put such a parameter last.
- An attribute cannot stand before a field or a function inside a struct.

Decided on 25 December 2026, after the maintainer left the choice to Claude: **functions inside a struct do not accept
attributes.** The grammar stays as it is, because new grammar rules are a last resort. A struct function that needs an
attribute, such as `@receipt`, calls a function outside the struct that has it. E0129 says so.

`tools/gijk_parse.py` still differed from the grammar in SPEC 3.1, so it was corrected again:

- It accepted attributes inside structs, an empty `( )` as a value or type, an empty `< >`, an enum case with an empty `( )`,
  `a..` outside `[ ]`, a named argument inside `[ ]`, `a || b`, values inside the name after `extern`, and two statements on one
  line when the first one ends with a block.
- It rejected `List<i32>` as a value on its own, and `?? return` before a closing bracket.
- It now checks that enum cases start with a capital letter and that names bound by a pattern start with a small one.
- Code that is nested too deeply for Python counts as rejected.

## Step 1.4: Formatter and speed

Decided by the maintainer on 25 December 2026, and newer than plan v9.1:

- **`not` before a comparison needs `( )`** (E0128). The grammar reads `not a == b` as `(not a) == b`, Python as
  `not (a == b)`. The same holds for `!=`, `<`, `<=`, `>` and `>=`. The grammar itself did not change. `SPEC.md` 3.2 and
  `tools/gijk_parse.py` have the rule too.

Choices where the plan says nothing:

| Decision | Reason |
| :--- | :--- |
| `gijk fmt` keeps the line breaks inside a statement and does not split long lines. | The plan asks for blocks, indentation, blank lines and comments. Where to split a long line is a matter of taste. |
| Up to one blank line between statements is kept. | Blank lines group code, but two say no more than one. |
| Imports, constants and `extern` functions without a body may follow each other without a blank line. | The plan's own examples do this with imports. Everything else gets exactly one. |
| Every attribute gets its own line, and there are two spaces before a `//` at the end of a line. | One layout for all files. |
| Blocks inside `( )`, `[ ]`, `.{ }` and texts stay `{ }`, and so does a block that has something after it on its line. | SPEC 3.2 allows only `{ }` there. |
| In rare code, such as `if match a { ... } { ... }`, one block cannot be written with `:`. Then the whole file stays `{ }`. | SPEC 3.2 allows one style per file, and adding `( )` would change the tree. |
| In a `:` file, the column of a comment decides which block it belongs to. | Nothing else tells whether a comment ends one block or starts the next line. |
| `gijk fmt` reads its own result again. If the tree or a comment differs, it leaves the file alone and reports E0901. | A mistake in the formatter must never damage a program. |
| A file with errors is not changed. Windows line ends stay as they are. | Formatting should be safe to run at any time. |
| Without a file name, `gijk fmt` takes every `.gijk` file in this folder and below, except in folders that start with `.`. | As in other languages. |
| Errors in a command point at the command line, as errors in code point at the code. | All errors go through one engine and look the same. |
| Exit codes: 0 fine, 1 errors or files that would change, 2 wrong use. | Scripts and CI can tell them apart. |
| E0127: `none -> return x` gets its own message. | The grammar allows only a value after `->`, and `return` there is an easy mistake. |

## Step 2.1: Names and types

Some examples of the plan write `! Error`, but no section defines it. Step 2.4 defines it, see below.

Choices where the plan says nothing:

| Decision | Reason |
| :--- | :--- |
| A number that nothing decides is `i64`, or `f64` with a `.`. | Large enough for everyday work, and the word-count example uses `i64`. |
| The type of a literal may be decided later: `var t = 0` becomes `u8` when a `u8` is added to it. | Without this, simple loops over `u8` or `f32` need type notes. |
| `print(5 * x)` with `x: f64` works, but a variable that was set to `5` never becomes a float. | A literal has no type of its own, a variable has. |
| A text literal in a list, a map or an open `?T` is a `String`; otherwise it is a `str`. | Views may not be stored in containers. |
| A private function without `->` gets its result type from its `return` lines. | The reference program in SPEC 3.6 needs it. |
| A parameter without a type looks at containers (`view T`) and texts (`str`). The first call decides. | "Reading needs no mark" (plan 2.6). |
| `self` without a type is `view` of the struct. | The most common case, and it follows the rule above. |
| `view i64` is the same type as `i64`, and so for all numbers, `bool` and `str`. | Looking at a number and copying it cannot be told apart. |
| A new local cannot have the name of another local that can still be used. | Avoids mistakes that Python users know well. |
| `try` needs the error type of the function, or `Error` (step 2.4). | No other hidden conversions. |
| An error that is not handled is E0214, also when the result is not used. | An error should never disappear silently. |
| Reading an element with `[ ]` needs `usize`; a `for` over `0..xs.len` gives it. | No implicit conversions between number types (plan 2.6). |
| In a pattern, a name after `none` holds the value inside the optional. | The reference program in SPEC 3.6 needs it. |
| `match` on a variable gives views of its parts; on a new value, the parts themselves. | Nothing moves out of a variable by accident. |
| `==` and `<` work on texts and floats. Structs and lists need `Eq` from step 5.2. | Comparing text is stage 1. Floats compare as in C and Python. |
| `import a.b` reads `a/b.gijk` next to the main file. Files may import each other. | The simplest rule until packages exist. |
| `FileError` has the cases `NotFound`, `NotAllowed`, `NotText` and `Failed`, each with `path`. | The plan uses the type but does not list its cases. |
| `usize` and `isize` literals may use 64 bits. | 32-bit targets come in Phase 5. |
| Codes E0201 to E0299 belong to names and types. | E0301 to E0305 are the five memory rules. |

## Step 2.2: Typed HIR, moves and drop

| Decision | Reason |
| :--- | :--- |
| Generic functions have one HIR. The C emitter fills in the types. | A generic body is checked once, as step 5.2 asks. |
| A value that only some paths moved gets a flag that is tested while the program runs. | The rule says values end at the end of their block. Ending them earlier on some paths would break it. |
| A value without a name ends with its statement. When a `let` still looks at it, it ends with the block. | Memory is freed early, and `let t = s.copy().trim()` works. |
| In `a[i] = v`, `a.b += v` and similar lines, `v` comes first and the place second. | `v` may change the list, and then an earlier place would be wrong. |
| Values in a text are all computed before the first part is shown. | A function that prints or stops then acts as in Python. |
| Parts of an expression that can affect each other get their own C statements. | C does not say which part runs first; Gijk does: left to right. |
| Nothing moves out of a part of a value that stays (E0314). | The memory model has no rule for half a value. |
| A struct with a `drop` function moves, also when all its fields are plain. | Otherwise `drop` would run twice. |
| Codes E0310 to E0314 belong to moves. | E0301 to E0305 are the five memory rules. |

## Step 2.3: Runtime

| Decision | Reason |
| :--- | :--- |
| `gijk_rt.h` has macros that write one struct and its functions for each type. | A debugger then shows real types, and no `void *` can hide a mistake. |
| `Map` keeps its entries together, in a second array next to the hash table. Removing one moves the last entry to its place. | Going through a map is as fast as going through a list, and it needs no iterator type. |
| A `String` with capacity 0 points at a literal. It copies the text when it grows. | "A literal becomes a `String` without allocating" (SPEC 3.4). |
| `drop` still runs for items of a list in a region; only giving memory back does nothing there. | A `drop` function may do more than free memory. |
| A stop prints to the error output and ends with exit code 101. A hook can replace the message. | Different from 1, which means that `main` returned an error. |
| Floats show as few digits as give the same number back, and always a `.` or an exponent. | As in Python: `0.1`, `1.0`, `1e-07`. |
| Without an operating system, the host sets the heap, the output and the hash key. | The header cannot know them there. |
| `GijkStackRegion` is tested in C only. Before the language offers it, check its memory against the aliasing rules of C. | Its bytes are declared as `char`, and strict compilers may treat other types in them as separate. |

## Step 2.4: C23 emitter

| Decision | Reason |
| :--- | :--- |
| **`Error`** is a struct with a message in the standard library. SPEC has the rules under 3.4. | You left this one to me. It needs no grammar, and `main` can use one error type for everything. |
| Only `return` of a type that is used after `!` somewhere turns into `Error`. | Returning the wrong struct by mistake must stay an error. |
| C functions have the module or struct name in front: `words_count_words`, `Account_show`. | Names such as `printf` and `remove` are free in Gijk but not in C. |
| Loops become `while (true) { if (!c) break; ... }`. | C may assume that other loops end. |
| Each variable has one name in the whole C function: `i`, `i_2`. | Blocks then need no extra braces, and no name hides another. |
| A stop in a statement over several lines names the line of the part that failed. | More useful than the first line. |
| `gijk run` uses `-O1` and `gijk build` uses `-O2`. | Starting soon matters for one, speed for the other. |
| `gijk` tries `clang`, then `gcc`, then `cc`, with `-std=c23` and then `-std=c2x`. | gcc 13 and older clang only know the second name. |
| The runtime header is inside the `gijk` program. | One file is enough to install. |
| A struct shows as `Point.{ x: 1 }`, an enum as `Shape.Circle(r: 2.0)`, and texts inside other values with quotes. | It looks like the code that makes it. |
| `inout` has no `restrict` in C. | The plan allows it only after Phase 3. |

## After step 2.4: a full stack

| Decision | Reason |
| :--- | :--- |
| The system notices a full stack, and the runtime turns its signal into a normal stop. Calls have no check of their own. | A check in every call made a small recursive test (`fib(38)`) 10 to 35 % slower with clang 18 and gcc 13 on a shared cloud machine. The signal costs nothing until it happens. |
| The message names the first line of a function in the circle, not the line of the call. | The call is not known without a cost in every call. |
| Any other bad memory access still ends as before. | It would be a mistake in Gijk, and must not be hidden behind this message. |

## Steps 3.1 and 3.2: Regions, views and exclusive access

Both steps are one checker, `src/verify/region_checker.cpp`, because `check` in the model handles them together.

**The model and its proof changed in two places.** The statement of the main theorem is still the same, word for word, and Lean
accepts the whole proof without gaps or new axioms.

1. **Loops: accepts more programs.** The model rejected a loop that gives a variable a new value and then gives it away, such as
   `for ...: buf = [i]; eat(buf)`. Now a loop may lose a value or a view, as long as nobody uses it in a later round or after the
   loop (`loopSt`). On 20,000 random programs the model accepts 48 more than before, and none that it accepted is rejected.
   Rahmatulloh left this choice to Claude on 25 December 2026.
2. **Values made from several others: new in the model.** `from a, b`, and a struct with parts from two parameters, were in the
   checker but not in the proof. A value now has a list of regions in the model too (`join`, `mapRets`, `Stmt.both`), and it is
   usable while all of them are there. With one region in the list, every rule is what it was: on 121,049 random programs without
   the new shapes, the old and the new model give the same verdict every time. `proofs/Needed.lean` shows the rule at work.

| Decision | Reason |
| :--- | :--- |
| A message code can have variants, such as `msg("E0304", "reset")`. | The plan has one code for each rule, but a rule can be broken in several ways that need different help. |
| A value made from several others can have several regions. It is usable while all of them are there. | A struct can take parts from two parameters. Proved, see above. |
| When a variable is in one region or another, depending on the path, it cannot be used after that. The same holds for a view of one variable or another. | The model says so. A view of a text in the program itself fits with every other view, so `var best = ""` works. |
| A value ends just before its region ends or is reset, also when its variable lives longer. | Otherwise `drop` would read freed memory at the end of the block. |
| **Differs from the plan.** Rule 2(d) says that an owned result in a caller's region always needs `from`. When exactly one parameter can give the result its memory, and it is passed by value, a missing `from` means that one: `fn person(name: String) -> Person`. | Everyday code stays free of a word about memory (plan section 2.2). There is only one possible answer, so gijk fills it in, and the model always sees it written. Rahmatulloh left this choice to Claude on 25 December 2026. |
| The cost: `fn shout(s: String) -> String` that makes a new text gives a result that ends with `s`. When `s` is in a region, storing the result outside needs `.copy()`. | There is no way to say "in no region" in a signature. Code without regions does not notice, and all test programs still pass. See `tests/too_strict/new_text_from_a_function.gijk`. |
| With several such parameters, or with one that is `inout`, `from` is still needed when the result holds one of them: `fn pick(a: String, b: String) -> String from a`. | The caller must be able to trust the signature. The error shows the line to write. |
| Without `from`, a result that borrows from one of several parameters is an error only when it really does so. | `-> str` for a function that returns only fixed texts needs no `from`. |
| A region is lent as `r: inout Region`. `r: Region` is E0306. | A region that moves would leave pointers to its old place. |
| Two `inout Region` parameters may be the same region, and they do not count for rule 2(c). | As in the model. |
| A plain value such as a number counts as "in no region", so `f(inout list_in_region, inout count)` is rejected. | Rule 2(c) without looking at types; the plan asks for that. See `tests/too_strict/`. |
| `inout str`, and `T = str` for a general type `T`, are E0301. | They would store a view where the checker does not see it. |
| A text in a tuple in a list is a `String`: `[("x", 1)]`. | Same rule as for a text in a list. |

Closures do not exist yet, so "closure captures count" in rule 3 has no test. It must come together with closures.

## Step 3.3: Cross-check against the proof

| Decision | Reason |
| :--- | :--- |
| `tests/model_diff/` compares gijk with the model on programs that `proofs/Fuzz.lean` prints. ctest runs 150 of them; the 100,000 need Lean and are run by hand. | Lean is not on the CI machines, and the 100,000 take a few minutes. |
| Half of the generated programs have one planted mistake, never two. | A second mistake would hide a hole. The first version of the generator missed two of six rules that I took out of a copy of gijk on purpose; this one finds all six. |
| The generator leaves out what Gijk has no words for: a move out of an `inout` parameter, `x = x.pop()`, and "no region" as a region argument. | The model has them, but no Gijk program does. |
| `src/verify/hir_sanity.cpp` checks everything once more just before C is written. When it finds something, gijk stops with E0911 and writes no C code. | A mistake in the compiler must not become a program that touches freed memory. |
| `tests/too_strict/` holds safe programs that are rejected, `tests/unsound/` programs that were accepted by mistake. A test checks that both stay rejected with the error in their first line. | The first list shows what a later version could allow, the second must never shrink. |

## Step 3.4: Check and fix

| Decision | Reason |
| :--- | :--- |
| `gijk fix file.gijk` writes the file only when it passes every check afterwards. Otherwise nothing changes, and it shows the mistakes. | A half corrected file would be harder to understand than the old one. |
| It makes only the changes that the plan lists, although other messages also know better code, such as a missing `pub`. Only the named file changes, not the files it imports. | Those are choices of the programmer. |
| It moves a new value to another region only when that is the one region that lives long enough, or when the container is in no region. Making it in no region would always work too, so it does not count as a second choice. | "Only one choice" in the plan can be read in two ways. With the strict one, gijk could not correct the example of plan section 2.5. |
| `inout` parameters are `restrict` in C, except `inout Region`. | Rule 3 promises that nothing else in the call reaches them. The same region may be lent twice. |
| Messages of the memory rules say first what would go wrong, then which rule it breaks. E0302 for the example in plan section 2.5 keeps the words of the plan. | Step 3.4 of the plan. |
| On Windows the tests run the sanitizer with `handle_segv=0`. | It would report a full stack before the runtime can. Uses of freed memory are reported as before. |
| `gijk run --sanitize` on Windows needs the folder of the sanitizer DLL of clang in `PATH`. The tests find it themselves. | clang does not link the sanitizer into the program there. |

### The first hole: a change through a view

On 25 December 2026, before any release, the compiler accepted `var ys = xs` followed by `ys.append(...)`, where `xs` is a
`view`. The caller could then read freed memory (`tests/unsound/change_through_view.gijk`). The mistake was in the checker of
types, `src/sema/checker.cpp`: it asked if the variable was a `var`, and not if it only looks at something. The Lean model cannot
see this, because it has no way to write a change through a view. Two places refuse it now: the checker of types (E0245), and
`hir_sanity`, which looks for it once more just before C is written.

When a copy is suggested for `let v = view xs[0]`, the new line is `let v = xs[0].copy()`: the copy is a value of its own, and
can be given away.

## Step 4.1: Export to C

| Decision | Reason |
| --- | --- |
| The names in C are the names in Gijk, without a prefix. A name that C, C++ or the C library uses is an error (E0333). | The header should look as if a person wrote it. A library that defines `read` would break the program around it. |
| Every pointer in the header is followed by its length: `text, text_len`. A view result gives its length in `*result_len`. | The plan gives the pair only for arguments. |
| The number of an error is its case, and the first case is 1. All enums start at 1 in C. 0 means that it worked. | One enum in the header serves for values and for errors, and `price(...) == PriceError_Empty` reads well. |
| The values inside an error case do not reach C. An error that is a struct, such as `Error`, is always 1. | The plan asks for an `int32_t`. See "Later". |
| `?T` becomes a `bool` and `*result`. `?T ! E` is refused. | Two answers in one number would be easy to read wrongly. |
| `String` and `List<T>` results are copied into memory that C frees with `name_free`. | The C code cannot know in which region Gijk made them. |
| `String`, `List`, `Map` and `Pool` arguments are refused, with `str` or `view [T]` as the suggestion. | C did not get that memory from Gijk. |
| Text must be UTF-8, and every `bool` and enum must have one of its values. Otherwise the program stops. | Gijk code relies on both. The check of a long text costs time; numbers cost nothing. |
| Two arguments that Gijk only reads may share memory. | Nothing changes them. |
| `result` and `result_len` are not checked against the other arguments. | They are written after Gijk code has finished. |
| `gijk_set_trap_hook` sets one hook for all Gijk libraries in a program, and the program ends when it returns. | Going on after a stop would leave half-changed values. On Windows each DLL has its own hook. |
| `@export_c` has no effect in `gijk run` and in `gijk build` without `--lib`. | The same file can be a program and a library. |
| `gijk build` does not write over a `.c` or `.h` file that it did not make (E0915). | `gijk build --lib shop.gijk` next to a hand-written `shop.c` would destroy it. |
| In the checker, a number behind an `inout` parameter keeps its region when it changes. | `if n > 2: n = 1` was refused with E0302, although a number has no memory that could be freed. The Lean model has no numbers, so no rule of it changes. |

## Step 4.2: Import from C

| Decision | Reason |
| --- | --- |
| `@c_import("zlib.h")` stands above `extern "C":`, and the block lists the functions that the file uses. gijk compares each line with the header (E0340), and `gijk fix` writes the right one. | The grammar of SPEC 3.1 asks for the block. The list also shows a reader which C functions a file can reach. |
| Types, enums and constants of the header need no list. They can be used in this file only. An own name with the same spelling wins. | A header brings hundreds of names, and other files should use the safe functions around it. |
| `c_int` is `i32`. `long` is the number that it is on this system, under the name of the header (`uLong`). | Every system that gijk supports has an `int` of 32 bits. `long` has 32 bits on Windows and 64 elsewhere. |
| An enum of C is a number with constants. | C may give a value that has no name, and a `match` in Gijk must cover every value. |
| Only `@trusted fn` may call C, take an address with `rawptr(...)`, or read from one (E0342). Holding and passing on a `rawptr` is allowed everywhere. | An address does nothing until somebody uses it. Step 6.1 turns this into the effect UnsafeFFI. |
| `rawptr(view xs)` and `rawptr(inout x)` give the address of the first item. Only memory of numbers, texts, addresses and structs of these has one (E0343). | C would see the inside of a `List` or a `String`, and could break it. |
| A `str` can stand where C wants a `c_str`. C gets a copy that ends with a zero byte, for the length of the call. A zero byte inside the text stops the program. | A `str` has no zero byte at its end. A text that silently ends early would be worse than a stop. |
| `.text()` gives `?String`, a copy. It is `none` for null and for text that is not UTF-8. | A view of C memory would have no region that gijk can check. |
| `gijk audit file.gijk` shows the comment above each `@trusted` function as its reason. Exit code 1 when one is missing. | The plan asks for the list. The exit code lets a project keep the rule in its tests. |
| The C code includes the real header, and checks the size and every field of its structs when it is compiled. Programs with C headers are compiled with `-fno-strict-aliasing`. | A wrong copy of a declaration must not compile. C may read Gijk values through its own types. |
| `-lname`, `-Lfolder` and `-Ifolder` mean the same as for clang. | People who use C libraries know them. |
| gijk loads libclang when it reads the first header, and `third_party/clang-c` has its declarations. `GIJK_ENABLE_LIBCLANG` is on by default, and turns `@c_import` off for those who want that. | One program works on every computer, with the libclang that comes with the clang of the user, and nothing more is needed to build gijk. CI installs zlib and sqlite3 on Linux for the tests. Rahmatulloh agreed to that on 25 December 2026. |

## Step 4.3: Editor and install

| Decision | Reason |
| --- | --- |
| `gijk-lsp` checks the whole program again after every change. | It takes a few milliseconds, and the editor always shows the same as `gijk check`. |
| When a file in a folder below is open, its imports count from the nearest folder above where all of them exist. | `import tools.math` counts from the folder of the program, and an editor does not say which file that is. |
| VS Code gets its colours from a small list of patterns, and other editors from the Tree-sitter grammar. | VS Code cannot use Tree-sitter grammars of extensions. |
| The Tree-sitter grammar accepts a little more than gijk. `src/parser.c` is made from `grammar.js` and is in the repository. | Colours must also work in code with mistakes. Editors build the grammar from the repository without other tools. |
| Files are formatted when they are saved in VS Code. | One layout for all Gijk code. Everybody can turn it off. |
| A release has one program for each system, and a person publishes the draft that CI makes. | A release cannot be taken back. |
| The programs for Linux are built on Ubuntu 22.04. The one for macOS works on both kinds of Mac. | They run on every system that is not older. |
| Install scripts change nothing outside the folder of the user, need no `sudo`, and check the checksum. | A page that says `curl ... \| sh` asks for a lot of trust. |
| The version is 0.1.0-dev until v0.1 is released in step 8.4. The release workflow refuses a tag such as `v0.1.0` while `-dev` is in `CMakeLists.txt`. | Nobody can mistake it for the release, or release it by accident. |
| The extension for VS Code and the Tree-sitter grammar keep the plain number 0.1.0. The extension is marked as a preview. | VS Code accepts only three numbers as a version. |

## Step 4.4: Input, numbers, time, random

| Decision | Reason |
| --- | --- |
| `NumberError` and `InputError` show as a sentence: `"abc" is not a number`, `"1.5" is not a whole number`, `"300" is too large for its type`. Other enums, `FileError` too, still show as `FileError.NotFound(path: "x")`. | People who type something see these messages. SPEC 3.4 shows the form of `FileError`. |
| For `"abc"`, the message is `is not a number`, also when a whole number was asked for. The plan's example says `is not a whole number`. | The plan gives the error only the text, so it cannot know which type was asked for. `is not a number` is true for both. |
| `NumberError` holds the text without the spaces around it. A message shows at most 60 bytes of it. | A line of many megabytes would fill the screen. |
| A number below the smallest one of its type is also `TooLarge`. Its message says `too small`. | The plan has two cases. |
| `parse` accepts `.5` and `5.`, and not `1_000`, `0x10`, `inf` or `nan`. A float nearer to 0 than the smallest one becomes 0. | A sign, digits, a point and an exponent, as the plan says. The rest is as in C and Python. |
| `NumberError`, `InputError` and `Random` need no `import`. | `FileError` does not either, and SPEC writes `Random.seeded(n)` without a module. |
| `random.pick(xs)` gives `?view T`: `none` for an empty list. | An empty list happens in normal use, so it must not stop the program. |
| `random.between(a, b)` also takes the larger number first. | It has one clear meaning, and no way to fail. |
| Random numbers come from SplitMix64, and too large values are drawn again, so nothing is more likely than the rest. Every thread starts at a random value of the system. | Small, fast, and the same on every system for `Random.seeded`. It is not for secrets, and the comments say so. |
| `time.now()` gives a `DateTime` with `year`, `month`, `day`, `hour`, `minute` and `second`. It shows as `2026-12-25 18:30:05 UTC`. | Programs need the parts, and people want to read it. |
| `io.read_line` uses the `stdin` of C. | It reads in blocks, and a C program that calls Gijk code loses no input. |
| A line that is not UTF-8 is an error, and the next call reads the next line. A line that does not fit in memory is `InputError.Failed`. | A program can skip a bad line. No input stops it. |
| `gijk run file.gijk` gives every word after the file to the program, so `-lz` must stand before it. | `python file.py words` works like this too. |
| While a program runs, a Windows console shows UTF-8. At the end it gets its old setting back. | Names in every language work, and other programs notice nothing. |

## Step 4.5: Files, lists, text, sets

| Decision | Reason |
| --- | --- |
| `FileError` gets `NotEmpty` and `DiskFull`. | A full folder and a full disk are things that a program can react to. |
| `write_text` writes into the file itself. When the disk gets full, a part of the text can be there. | A second file that takes the place of the first one would lose its rights and links. The error says that it failed. |
| `remove` deletes a link, and not what it leads to. | Nobody loses files that are somewhere else. |
| `make_dir` is content when the folder is there, and fails with `Failed` when a file has its name. | Most programs only want the folder to be there. |
| `list_dir` and `glob` give sorted names, in the order of their bytes. | Systems give any order, and a program should do the same everywhere. |
| `glob` leaves out names that start with a `.`, does not follow links for `**`, and gives an empty list when nothing fits. A folder that it may not read is an error. | The first three are as in shells and Python. Leaving out files in silence would be worse than an error. |
| `sort` uses about as much extra memory as the list, from the heap. | It keeps the order of equal items and is fast for every input. |
| Texts are sorted by their bytes, so `Zoe` comes before `ali`. | It is the same on every system, and it is how `<` works. |
| `upper` and `lower` use the tables of Unicode 15.1, with letters that become two (`ß`, `SS`) and the last sigma of a Greek word. `tools/unicode_tables.py` makes the tables. | They are the same on every system and in every language. |
| A set is a `Map` without values, in the compiler and in the C code. | One table, one set of memory rules, and nothing new to prove. |
| `[ ]` does not work on a set, and says so. | A set has no order. |

The tests found an older mistake: a list of a simple enum, such as `[Color.Red]`, did not compile. It works now, and
`tests/run/55_lists_and_text.gijk` has one.

## Step 4.6: gijk test

| Decision | Reason |
| --- | --- |
| A failed check stops its test, like a wrong index does, with the exit code 101. | There is one way to stop, and one form of message with the place. |
| The three functions of `std.test` are written in Gijk without a body, and the compiler puts the check where the call is. | Only so can the message name the line of the call. No new syntax is needed. |
| `equal` reads a `String` and a `str` as the same type, like `==`. | `test.equal(tidy(name), "ali")` must work. |
| `equal` also takes simple enums and handles. | `==` compares them too. |
| Each file with tests becomes one C program, which gets the number of a test. | A process for each test is cheap this way: the C compiler runs once for each file. |
| `gijk test` runs the tests of a file only for that file, not again for each file that imports it. | Nobody wants the same test twice. |
| For a file in a subfolder, imports start in the nearest folder above it where all of them are found, as in the editor. | `tools/words.gijk` can say `import tools.more`, as it does in the program. |
| A word that is no file or folder is a part of the names of tests. | It needs no option. |
| Output of a test is only shown when it fails, and at most its last 10,000 bytes. | The summary stays readable. |
| Without any test, the exit code is 1. | A wrong name in a CI file must not look like success. |
| There is no time limit. | Nobody can say what is too long for all programs. |
| The programs 53 to 56 of `tests/run/` became Gijk tests in `tests/std/`. `test_input.py` and `test_files.py` stay. | Those two need a terminal, pipes, rights or a comparison with Python. |

## Step 4.7: More random safety tests

| Decision | Reason |
| --- | --- |
| The random programs are not compared with the Lean model. They run with the memory sanitizer instead. | The model has no fields, maps, texts, errors, `break` or early `return`. |
| Each random program is repaired with the errors that gijk reports, until gijk accepts it. | Nearly every random program breaks a rule. Repaired ones stay close to the border between allowed and not allowed, where mistakes hide. |
| A program also keeps a copy of what each view shows, and compares it at every later use. | The sanitizer sees freed memory, but not a value that changed while something looks at it. |
| Each program also gets one planted mistake, and gijk must report it. | This finds rules that are missing, not only rules that are wrong. |
| `ctest` runs 200 programs, and the 10,000 are started by hand. | The long run takes over 3 minutes on 4 cores. |
| E0302 has a second message for an `inout` value that is replaced on one path only. | The old message named the wrong cause. The rule did not change. |
| That program is in `tests/too_strict/`. | It is safe, and gijk rejects it because the rule looks at both paths together. |

## Step 4.8: The flagship replacement

| Decision | Reason |
| --- | --- |
| The C program is darkhttpd, at one fixed commit. Rahmatulloh chose it on 25 December 2026. | It is small, has tests of its own and a free license, and reads what strangers send. |
| Its code is not copied into this repository. A script gets it and puts the Gijk part in. | Everybody can see what is original and what changed. |
| The Gijk functions give the places of the parts, and C copies them. | No memory passes from one language to the other, so nobody can free it twice. |
| A zero byte ends a header, as in the original. | The two should be the same for every request, also for broken ones. The fuzzer checks that. |
| 24 hours of fuzzing are 5 machines of GitHub with 5 hours each, or one day on a computer at home. | GitHub stops a job after 6 hours. The report says which one it was. |
| The beginner test records minutes, error numbers and own notes, in a file that the person reads and sends. | The plan asks for a script that records nothing personal. |
| Gijk explains five more habits from Python: `f"..."`, `{}`, `str(x)`, `input()` and `split()[0]`. | Preparing the beginner test showed messages that did not help there. The grammar did not change. |

## Gate 4: two checks move to step 8.4

| Decision | Reason |
| --- | --- |
| The two checks that need people move to step 8.4, together with v0.1: a new user who follows only the README, and 5 Python users for the beginner test. Rahmatulloh decided this on 25 December 2026. | Rahmatulloh does not want to spend time on finding people before that. |
| Gate 4 is now only its technical parts, and the two checks belong to Gate 8. **Nobody has done them yet**, and nothing may say that they passed. | A check that nobody has done is not a check that passed. |
| Phase 5 may start when the 24 hours of fuzzing are clean. | The technical parts of the gate do not depend on people. |
| Phases 5 to 7 have no version number. | There is no public release before step 8.4. |
| v0.1 is not released or announced before both checks have passed. Until then Gijk is called "Python-like", and not "as easy as Python". | Section 2.2 of the plan asks for the test with real people before v0.1. |

## Later

- For editors: names that complete while you type, and all uses of a name.
- For C headers: functions that C calls back, a `long` with a name of its own, and `sandbox =` (step 5.1).
- For C code: objects of Gijk that C keeps without looking inside, such as a `Map`, and the text of an error.
- The Lean model has no struct fields, maps, texts, `break` or early `return`; step 3.3 tests them only by hand. Rahmatulloh
  agreed on 25 December 2026 to close this in two steps:
  - Step 4.7 (done): at least 10,000 random programs with these parts and with errors, run with the memory sanitizer.
  - Step 8.3, before v1.0: the Lean proof for the same parts, errors included.
- New in the plan, all as library functions of SPEC 3.5: input, numbers, time and random (step 4.4), files, lists, text and
  sets (4.5), `gijk test` (4.6), scripts and project tools (5.6), and debugging in VS Code (5.7). The replacement of a C parser is now step 4.8.
- Look again at attributes on functions inside a struct if real code, such as the standard library, shows that the extra
  function is awkward.
- For step 5.3: a small type in `std` for a piece of a text: its start and end as plain numbers, which a struct may store, and which become a
  view again together with the text they belong to. Only a library type, with no new grammar and no change to E0301. Rahmatulloh
  agreed on 25 December 2026 to note it. The darkhttpd parser of step 4.8 had to write such a type itself, `Part`, for every
  piece of a request; there it is a piece of bytes, so the type should work for `view [u8]` too.
- For step 6.3: try `rustls` through its C interface as the TLS library of `std.http`, and compare it with a TLS library written in
  C on speed, size, and how easily users can install it. TLS reads what strangers send, so a memory mistake there is dangerous.
  Rahmatulloh agreed on 25 December 2026 to note it.
- Colours in terminal output.
- For step 5.3, from the case study of step 4.8: `text.bytes()`, which gives a `view [u8]` of a text, and constants that are lists. The first is a
  library function. Rahmatulloh decided on 25 December 2026 that both come in that step.
- Warn about invisible characters that reorder text in comments and strings.
- After 1.0: a Gijk library for building web pages, with no new grammar. Look at it again if browsers give WebAssembly direct
  access to the page. Until then the page stays in HTML and JavaScript, and Gijk does the heavy work through WebAssembly,
  from Phase 5.
