# What is proved about memory safety, and what is only tested

A program that gijk accepts, and that has no `@trusted` function, should never read or write freed memory, and no value that a view looks
at should change. This page says how sure we are of that, part by part.

| Part of the language | Proved in Lean | Compared with the model | Tested with random programs | Tested by hand |
| --- | --- | --- | --- | --- |
| Lists, views, regions, `inout`, moves, loops, `if`, calls with `from` | yes | yes | yes | yes |
| Fields of structs | no | no | yes | yes |
| `Map` and `Set` | no | no | yes | yes |
| Texts: `str` that looks at a `String` | no | no | yes | yes |
| Enums and `match`, `?T` | no | no | yes | yes |
| Errors: `try`, `catch`, values in errors | no | no | yes | yes |
| `break`, `continue` and early `return` | no | no | yes | yes |
| `Pool` and `Handle` | the table of the pool | no | no | yes |
| Tuples, generic functions, slices | no | no | no | yes |

- **Proved** means: `proofs/Proof.lean` shows it for the model in `proofs/Model.lean`. The proof is about the model, not about the C++
  code of gijk and not about the C code that it makes.
- **Compared with the model** means: gijk and the model gave the same verdict for random programs (`tests/model_diff`).
- **Tested with random programs** means: `tests/safety`. These parts are tested and **not proved**. A test can only find
  mistakes, and never show that there are none.
- **Tested by hand** means: `tests/test_regions.cpp`, `tests/run`, `tests/std` and `tests/unsound`.

Not covered by any promise: `@trusted` functions, C libraries, the C compiler, and the runtime `runtime/gijk_rt.h`, which is
C code with tests of its own.

## Runs

| Day | What | Result |
| --- | --- | --- |
| 25 December 2026 | `python3 tests/safety/safety.py build/gijk clang 10000 1` on Linux: 10,000 programs with 240,215 statements, clang 18 with ASan | No wrong use of memory, and no value changed under a view |
| the same run | 10,000 planted mistakes of 43 kinds, one in each program | gijk rejected every one |

Every test run repeats this with 200 programs.

A test like this is only worth something if it can fail. So one rule at a time was switched off in gijk, to see if the random programs
notice it without the planted mistakes:

| Rule that was off | Found by |
| --- | --- |
| E0302, regions and `from` | 4 of 400 programs |
| E0303, exclusive access | 1 of 400 programs |
| E0304, changes while something looks | 1 of 100 programs |
| E0310, use after a move | 1 of 100 programs |
| E0312 | no random program, only the planted mistakes |
| E0314 | not measured |

Every mistake that is found gets its smallest program in `tests/unsound`, forever. CONTRIBUTING.md has the rules for that.
