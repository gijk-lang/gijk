# Status

What works now. Updated after every step of the Gijk Master Plan v9.1.

**Current step:** 1.3 (Parser), Phase 1.

## Works

- `SPEC.md` holds Part 3 of the plan (SPEC v0.4.1). `tools/gijk_parse.py` accepts every code block in it.
- The build: C++20 with CMake on Linux, macOS and Windows, with ASan and UBSan on Linux and macOS.
- `src/core/arena.hpp`: bump allocator.
- `src/core/interner.hpp`: one `uint32_t` number (`SymId`) for every name.
- `src/core/source.hpp`: source files, byte offset to line and column, counted in characters.
- `src/core/diag.hpp`: errors and warnings with a main span, notes, a help line and fixes, shown as terminal text or JSON.
- `src/core/messages.hpp`: every message in one table. A test checks all of them against plan section 2.2.
- `src/frontend/lexer.hpp`: turns a file into tokens and comments. `:` blocks and `{ }` blocks give the same tokens. It
  reports 21 kinds of mistakes (E0001 to E0021), each with a help line, and goes on after each one.
- `src/frontend/parser.hpp`: turns the tokens into a tree (`src/frontend/ast.hpp`) for the whole grammar of SPEC 3.1. It
  reports 26 kinds of mistakes (E0101 to E0126), shows several in one run, and stops at 1,000 levels of nesting.
- `tests/syntax/`: files that must be accepted and files that must be rejected. The parser and `tools/gijk_parse.py` agree on
  all of them, and on 1,000 randomly changed programs in every test run.
- `fuzz/`: libFuzzer targets for the lexer and the parser. `fuzz/CMakeLists.txt` has the commands.

## Does not work yet

- There is no `gijk` or `gijkc` program. The first command is `gijk fmt`, in step 1.4.
- Only the grammar is checked. Unknown names, wrong types and unknown attributes are not noticed until Phase 2.
- The values of numbers and text are not checked: `0x_`, a number that is too large, or an unknown `\q` in a text.
- E0302 has its message and layout, but nothing reports it until the region checker in Phase 3.

## Build and test

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DGIJK_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Expected last lines: `100% tests passed`, with 11 tests (9 on Windows).
