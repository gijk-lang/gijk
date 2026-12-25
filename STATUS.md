# Status

What works now. Updated after every step of the Gijk Master Plan v9.1.

**Current step:** Phase 1 is complete, and Gate 1 passed on 25 December 2026. Next: step 2.1.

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
  reports 29 kinds of mistakes (E0101 to E0129), shows several in one run, and stops at 1,000 levels of nesting.
- `tests/syntax/`: files that must be accepted and files that must be rejected. The parser and `tools/gijk_parse.py` agree on
  all of them, and on 1,000 randomly changed programs in every test run.
- `gijk fmt [--check] [files or folders]`: writes files with `:` blocks, 4 spaces and one blank line between declarations, and
  keeps every comment. Running it twice changes nothing. It checks its own result before it writes a file.
- `bench/parse.cpp`: measures lexing plus parsing of 100,000 generated lines on one core. Release builds took 30 to 52 ms
  (medians) on a shared cloud machine, an Intel Xeon at 2.3 GHz, with gcc 13 and clang 18 on 25 December 2026. The gate of
  Phase 1 is 100 ms, the later goal is 20 ms.
- `fuzz/`: libFuzzer targets for the lexer, the parser and the formatter. `fuzz/CMakeLists.txt` has the commands.

## Does not work yet

- `gijk` has one command, `fmt`. It cannot compile or run a program yet.
- `gijk fmt` does not split long lines.
- Only the grammar is checked. Unknown names, wrong types and unknown attributes are not noticed until Phase 2.
- The values of numbers and text are not checked: `0x_`, a number that is too large, or an unknown `\q` in a text.
- E0302 has its message and layout, but nothing reports it until the region checker in Phase 3.

## Build and test

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DGIJK_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Expected last lines: `100% tests passed`, with 13 tests (11 on Windows).

Speed, in a release build:

```
cmake -S . -B build-release -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target gijk bench_parse
build-release/bench_parse
```
