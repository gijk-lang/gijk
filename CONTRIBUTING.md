# Contributing to Gijk

Thank you for helping build **Gijk**! Gijk's core promise is **"Python-level ease when you want speed of thought, C/assembly-level control when you want speed of silicon, with zero forced ceremony."**

To protect the language from feature bloat and fragmentation as we grow, all contributions follow our **Zero-Grammar-Bloat Architecture Charter**:

## 1. The Zero-Grammar-Bloat Rule
- **Core Compiler (`src/`, `SPEC.md`) Stays Minimal & Domain-Agnostic:** Gijk provides general-purpose primitives (`region` arenas, `using r` allocators, `view`/`inout` references, `comptime`, `simd`, `@baremetal`, and `@c_import`).
- **At Most 40 Reserved Words:** The grammar uses 35. A new feature is first tried as a library function, an attribute or `comptime`.
- **No Domain Keywords in Core Grammar:** Pull requests proposing domain-specific keywords or syntax sugar (such as SQL queries, UI/JSX markup, HTTP routing DSLs, or ML tensor syntax) directly inside `SPEC.md` or `parser.hpp` will not be merged.
- **How to Bring New Domains to Gijk:** Build idiomatic Gijk library packages (`gijk.toml`) in companion repositories on top of `@c_import("header.h")`, `using r` regions, and `comptime`. This delivers zero-overhead C speed and Python-level ease for AI/ML, Graphics, Web, and Mobile without bloating the compiler for everyone else.

## 2. Core Compiler & Stdlib PR Standards
1. **Enforce All 5 Escape Rules:** Any change to HIR, escape analysis, or stdlib containers must pass all 5 compile-time memory-safety rules and include regression tests.
2. **Zero Warnings & Clean Sanitizers:** All C++20 compiler code must compile cleanly under `-Wall -Wextra -Werror` and pass AddressSanitizer + UndefinedBehaviorSanitizer (`ctest`) with zero leaks or UB.
3. **Strict `pub fn main()` Entry:** Top-level `.gijk` files contain only declarations (`fn`, `struct`, `enum`, `contract`, `extern`, `import`).

## 3. When the compiler accepts a program that touches freed memory
A hole in the memory rules is the worst kind of bug here, because people trust the compiler to find it. Such an issue gets the label **`I-unsound`**, and it comes before all other work.

1. **Report it** with the smallest program that shows it. A sanitizer report helps: `gijk run --sanitize file.gijk`.
2. **A permanent test for every hole.** The program goes to `tests/unsound/`, with the error that it must give in its first line. It is never removed, and never changed to make a test pass.
3. **Find out where the hole is.** If `proofs/Model.lean` accepts the same program, the model is wrong, and it is corrected and proved again first. If only the compiler accepts it, the compiler is corrected to agree with the model. If the model cannot describe the program, `tests/model_diff/README.md` gets a line about it.
4. **A patch release for every hole that can corrupt memory**, as soon as the fix is tested, and not together with other changes. Its notes say which programs are rejected now and how to correct them.
5. **No exceptions for popular code.** A program that needs the hole stops compiling. A rule is only relaxed when the relaxed rule is proved in `proofs/Proof.lean`.

The reverse, a safe program that is rejected, is not a hole. It goes to `tests/too_strict/`.

## 4. Licensing
By submitting a Pull Request to `gijk-lang/gijk`, you agree that your contribution is licensed under **Apache-2.0 WITH LLVM-exception** (see `LICENSE`).
