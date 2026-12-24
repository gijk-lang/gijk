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

## Later

- Colours in terminal output.
- Warn about invisible characters that reorder text in comments and strings.
- `README.md` still describes v8.2: `Handle<T, r>`, `! Async`, and "Zero-Cost C FFI". Update it to v9.1.
- `CONTRIBUTING.md`: add the line from plan section 2.8 about the limit of 40 reserved words.
