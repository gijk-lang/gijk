# Status

What works now. Updated after every step of the Gijk Master Plan v9.1.

**Current step:** Phase 4. All eight steps are done, and Gate 4 passed on 25 December 2026 in its technical parts. The two
checks with people, a new user with the README and 5 Python users with the beginner test, moved to step 8.4 and **have not
been done yet**. There is no release before them, so the version is 0.1.0-dev. Gates 1, 2 and 3 passed on 25 December 2026.
For Gate 3, the test programs ran with the memory sanitizer on Linux, macOS and Windows. The 100,000 generated programs ran
on one Linux machine, because CI has no Lean; CI repeats the comparison with 150 of them on every system.

## Works

- `SPEC.md` holds Part 3 of the plan (SPEC v0.4.1). `tools/gijk_parse.py` accepts every code block in it.
- The build: C++20 with CMake on Linux, macOS and Windows, with ASan and UBSan on Linux and macOS.
  The Gijk programs of the tests run with both on Windows too.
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
- `gijk check file.gijk`: finds mistakes in a program and the files it imports, without running it.
- `src/sema/`: modules and imports, declarations in any order, types of locals and of private functions from their use, `?T`
  with smart casts, `T ! E` with `try`, `catch` and `??`, `match` that covers every value, generic functions and structs, and
  constants. It reports 94 kinds of mistakes (E0201 to E0299). A type error shows where the needed type comes from.
- `gijk check --json file.gijk`: the same mistakes for editors and other tools.
- `gijk fix file.gijk`: adds `.copy()`, `var`, `inout` or `from`, or moves a new value to the region that lives long enough. It
  writes the file only when it has no mistakes left.
- `src/hir/`: the program in small steps, with every move, copy, drop, index check and overflow check written down.
  `gijk check --dump-hir file.gijk` shows it. Using a value after it moved, a value that is not set on every path, and
  taking a part out of a value are errors (E0310 to E0314). Values end in reverse order on every way out of a block.
- `src/verify/`: the memory rules of plan section 2.5. A program that breaks one of them is an error: E0301 (stored views), E0302
  (regions and `from`), E0303 (exclusive access), E0304 (changes while something looks) and E0306 (regions given away). The
  checker follows `check` in `proofs/Model.lean` case by case. The four programs of `proofs/Needed.lean` are rejected.
- `from` can be left out when only one parameter can give the result its memory.
- `tests/model_diff/`: gijk and the Lean model gave the same verdict on 100,000 generated programs on 25 December 2026. The
  34,523 accepted ones ran with sanitizers and without a report. Every test run repeats this with 150 programs.
- `tests/safety/`: 10,000 random programs with fields of structs, maps, sets, texts, enums, errors, `break` and early `return` ran
  with the memory sanitizer on 25 December 2026, without a report. 10,000 planted mistakes of 43 kinds were all rejected. This
  is **tested, not proved**. `SOUNDNESS.md` lists what is proved and what is tested. Every test run repeats this with 200
  programs.
- `src/verify/hir_sanity.cpp`: checks the memory rules and every drop once more just before C is written.
- `tests/too_strict/`: safe programs that gijk rejects, each with the reason.
- `inout` parameters are `restrict` in the C code.
- `runtime/gijk_rt.h`: the C23 runtime in one header, with regions, `List`, `String`, `Map`, `Pool`, checked arithmetic and
  `gijk_trap`. Tested in C with clang and gcc under ASan and UBSan, compiled freestanding, and run as wasm32.
- `gijk run file.gijk` and `gijk build file.gijk`: functions, structs, enums, `match`, `List`, `Map`, `Pool`, `String`, regions,
  optionals, errors and generics. A bad index, an overflow, a division by zero and a conversion that does not fit stop the
  program with the Gijk file and line. `gijk build --emit-c` writes the C code.
- `Error`: a general error type that takes in every other error, for `main` and scripts.
- A function that calls itself without end stops the program with a message and the line of a function in the circle.
- `tests/run/`: 52 programs with their output. Each one is compiled with clang and gcc, at `-O0` with sanitizers and at `-O3`.
- `io.ask` and `io.read_line` for the keyboard and for piped input, `process.args()`, `parse<N>()` for every number type,
  `fixed(n)` for floats, `std.time` and `std.random` (first day). Bad input is always an error that `catch` can handle.
  `tests/test_input.py` sends 1 GB through a pipe with flat memory use, a line of 100 MB, wrong UTF-8, an early end, and
  words with spaces and letters of several languages. On Windows, the arguments and file paths are UTF-8. Typing into a
  Windows console window works the same way in the code, but no test can press the keys there.
- `std.fs`: `write_text`, `append_text`, `exists`, `remove`, `make_dir`, `list_dir` and `glob`. `remove` never deletes a
  folder with something in it. Lists: `sort`, `reverse`, `find`, `contains`, `join`. Texts: `find`, `starts_with`,
  `ends_with`, `replace`, `upper`, `lower`. `Set<T>`: `insert`, `remove`, `contains`, `union`, `common`, `without` (all first
  weeks). `tests/test_files.py` compares files, patterns, every letter of Unicode 15.1 and sorted lists with Python.
- `bench/sort.gijk`: sorting 1,000,000 random `i64` took 78 ms, and 133 ms with `qsort` of C (`bench/sort.c`), as medians of
  11 rounds with clang 18 at `-O2` on 25 December 2026, on a shared cloud machine with 4 cores. With gcc 13 it was 85 and
  138 ms. `qsort` calls a function for every comparison, so this says more about `qsort` than about C.
- `gijk test`: runs every function with `@test`, each in its own process and several at a time. `std.test` has `equal`,
  `is_true` and `near` (first weeks). A failed check shows the file, the line and both values, and the exit code is 1.
  Normal programs have no tests in them. `docs/testing.md` explains it. `tests/std/` has the 47 tests of the standard
  library as Gijk tests, and `tests/test_gijk_test.py` tests the command itself.
- `gijk run file.gijk words`: the program gets the words. Options of gijk stand before the file.
- `gijk build --lib file.gijk`: a header, the C code, a static and a shared library from the functions with `@export_c`. The
  header works as C99 and as C++11. Every function checks its arguments first: null pointers, addresses, lengths, UTF-8, `bool`
  and enum values, and memory that an `inout` argument shares with another one. A type without a form in C is an error with a
  suggestion (E0330 to E0335). `docs/c-library.md` explains it, and the tests follow that page.
- `@c_import("zlib.h")` with an `extern "C":` block: the functions, structs, enums, type names and simple constants of a C
  header (E0335 to E0343). Only `@trusted` functions can call C. `gijk audit file.gijk` lists these functions with their
  reasons, and what gijk leaves out of each header. The tests use math.h, zlib.h, sqlite3.h and `tests/c_import/shapes.h`.
  gijk uses the libclang of the system for this. `docs/c-import.md` explains it.
- `tests/library/`: one library with every form of argument and result, used from C and C++, static and shared, with and
  without sanitizers. 16 broken rules must each stop the program with the right message.
- `gijk-lsp`: mistakes, fixes, types, declarations and formatting in editors. `editors/vscode` is an extension for VS Code, and
  `editors/tree-sitter-gijk` a grammar for other editors. `docs/editors.md` explains them.
- When the C compiler is missing, is too old, or has no C library, gijk says what to type on this system (E0908).
- `packaging/`: install scripts for Linux, macOS and Windows, and a Homebrew formula. `.github/workflows/release.yml` builds and
  tries the files of a release. **There is no release yet**, so the scripts have nothing to download.
- `docs/first-hour.md`: the first page for new users. The tests run its programs and compare what it shows.
- `examples/darkhttpd/`: the request parser of the web server darkhttpd in Gijk. The server passes its own tests with it, and
  1,000,000 random requests were read the same by both, and 25 hours of fuzzing on 5 machines found nothing. `docs/case-
  study-1.md` has speed, size and lines of code, also where C wins.
- `beginner-test/`: a task for people who know Python, and a script that checks it. `docs/beginner-test.md` is for the results.
- `bench/parse.cpp`: measures lexing plus parsing of 100,000 generated lines on one core. Release builds took 30 to 52 ms
  (medians) on a shared cloud machine, an Intel Xeon at 2.3 GHz, with gcc 13 and clang 18 on 25 December 2026. The gate of
  Phase 1 is 100 ms, the later goal is 20 ms.
- `fuzz/`: libFuzzer targets for the lexer, the parser and the formatter. `fuzz/CMakeLists.txt` has the commands.

## Does not work yet

- A text cannot be read byte by byte, and constants cannot be lists.
- Nobody has taken the beginner test yet. It comes in step 8.4, before v0.1.
- The comparison with the Lean model covers lists, views, regions and calls. Fields, maps, texts, `break`, early `return` and
  errors are not in the model. Random programs test them, but nothing about them is proved before step 8.3.
- `Pool`, tuples, slices and generic functions are not in the random programs yet. They are tested by hand.
- `parallel` and async have no checks. They come in Phase 6.
- A full stack stops the program with a message, but Windows does not get the place, and gcc not always. When the system
  gives a program a stack without a limit, there is no message.
- `test.equal` compares numbers, `bool`, texts and simple enums. Structs and lists follow in step 5.2.
- `gijk test` has no time limit, so a test that never ends must be stopped with Ctrl+C.
- `gijk fmt` does not split long lines.
- These parts of the language give E0205, "does not work in this version yet": closures, `parallel`, `comptime`, `contract`,
  `any`, functions as types, `sandbox` for C libraries, attributes other than `@export_c`, `@c_import`, `@trusted` and
  `@test`, `vec`, and the list functions that need closures.
- `with` lists are read, but their content is not checked before Phase 6.

## Build and test

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DGIJK_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Expected last lines: `100% tests passed`, with 39 tests when clang and gcc are installed.

With `sudo apt install zlib1g-dev libsqlite3-dev`, the tests of `@c_import` also use these two C libraries.

Speed, in a release build:

```
cmake -S . -B build-release -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --target gijk bench_parse
build-release/bench_parse
```
