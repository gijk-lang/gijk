# Decisions

Choices that the Gijk Master Plan v9.1 did not settle. The plan wins where they differ.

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

## Later

- Look again at attributes on functions inside a struct if real code, such as the standard library, shows that the extra
  function is awkward.
- Colours in terminal output.
- Warn about invisible characters that reorder text in comments and strings.
- `README.md` still describes v8.2: `Handle<T, r>`, `! Async`, and "Zero-Cost C FFI". Update it to v9.1.
- `CONTRIBUTING.md`: add the line from plan section 2.8 about the limit of 40 reserved words.
