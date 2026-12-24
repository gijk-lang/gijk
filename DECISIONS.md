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

## For step 1.2: one block style per file

SPEC 3.2 says "One file uses one style", and step 1.2 reports mixed block styles. The reference program in SPEC 3.6 breaks
this: `scale` uses `{ }` in a file of `:` blocks.

Choice: mixing styles in one file is an error. `{ }` after `catch` and in closures stays allowed in a `:` file. Step 1.2
rewrites `scale` in SPEC 3.6 with `:`. Claude made this choice, and the maintainer has not confirmed it yet. The other
option is one style per function.

## Later

- Colours in terminal output.
- `README.md` still describes v8.2: `Handle<T, r>`, `! Async`, and "Zero-Cost C FFI". Update it to v9.1.
- `CONTRIBUTING.md`: add the line from plan section 2.8 about the limit of 40 reserved words.
