# Status

What works now. Updated after every step of the Gijk Master Plan v9.1.

**Current step:** 1.1 (Foundation), Phase 1.

## Works

- `SPEC.md` holds Part 3 of the plan (SPEC v0.4.1). `tools/gijk_parse.py` accepts every code block in it.
- The build: C++20 with CMake on Linux, macOS and Windows, with ASan and UBSan on Linux and macOS.
- `src/core/arena.hpp`: bump allocator.
- `src/core/interner.hpp`: one `uint32_t` number (`SymId`) for every name.
- `src/core/source.hpp`: source files, byte offset to line and column, counted in characters.
- `src/core/diag.hpp`: errors and warnings with a main span, notes, a help line and fixes, shown as terminal text or JSON.
- `src/core/messages.hpp`: every message in one table. A test checks all of them against plan section 2.2.

## Does not work yet

- There is no `gijk` or `gijkc` program. The first command is `gijk fmt`, in step 1.4.
- Nothing reads Gijk code yet. The lexer is step 1.2 and the parser is step 1.3.
- E0302 has its message and layout, but nothing reports it until the region checker in Phase 3.

## Build and test

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DGIJK_ENABLE_SANITIZERS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Expected last lines: `100% tests passed, 0 tests failed out of 8`.
