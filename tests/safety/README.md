# Random programs for the memory rules

`tests/model_diff` compares gijk with the Lean model, which knows lists, views, regions and calls. These programs use what the
model does not have: fields of structs, maps, sets, enums, texts, `?T`, errors, `catch`, `break`, `continue` and early
`return`, together with regions, views, moves and calls.

```
python3 tests/safety/safety.py build/gijk clang 10000 1
```

The numbers are how many programs and where to start; another start gives other programs. `ctest -R safety` takes 200.

There is no verdict of a model here, so the test works in another way:

1. `generate.py` makes programs with correct names and types that break the memory rules by chance.
2. gijk names the lines. `safety.py` takes these statements out until gijk accepts the program, so what is left is close to
   the border between right and wrong.
3. Each accepted program is built with the address and undefined behaviour sanitizers and run with six inputs. Every view
   comes with a copy of what it showed at first, and later uses compare the two. So the test also sees memory that changed
   without being freed.
4. `planted.py` has known mistakes, each with its own values. One is put at a random place of every accepted program, and gijk
   must report an error in its lines.

The smallest program that goes wrong is saved in `tests/unsound`, after `safety.py` took out every statement that it does not need.

**Does it notice a hole?** With a copy of gijk that never reports one of these codes, the random programs alone found freed or
changed memory for E0302, E0303, E0304 and E0310 within 400 programs. For E0312 only the planted mistakes noticed it.

**What it does not cover.** Closures, `parallel` and async do not exist yet. Pools, tuples, generic functions, `@trusted` code
and C libraries are not in these programs. A passed test is not a proof.
