# Does gijk agree with the Lean model?

`proofs/Fuzz.lean` makes random programs, prints them as Gijk code and writes the verdict of the model in front of each.
`model_diff.py` gives them to gijk. Any difference is a failure. Every accepted program is also built with the address and
undefined behaviour sanitizers and run with four inputs.

`ctest -R model_diff` does this with the 150 programs of `sample.gijk` and needs no Lean. The full comparison does:

```
cd proofs
lean -o Model.olean -c Model.c Model.lean
LEAN_PATH=. lean -c Fuzz.c Fuzz.lean
leanc -O2 -o fuzz Model.c Fuzz.c
cd ..
python3 tests/model_diff/model_diff.py build/gijk clang proofs/fuzz 100000 1
```

The last two numbers are how many programs and where to start; another start gives other programs.

Half of the programs are made under the rules, half without the four newer ones, and half of each have one planted mistake
in one function. Only one, so that no other mistake hides it.

**Does it notice a hole?** Six copies of gijk with one rule taken out each differ from the model within 2,000 programs, and
in the sample too: `inout` arguments that outlive moved ones, `inout` arguments from different regions, the reset of a
region that was lent, a reset while a shorter-lived region is open, overlap in one call, and a missing `from`.

**What it does not cover.** It trusts the checker of types that nothing changes through a view, and that was wrong once: see
`tests/unsound/change_through_view.gijk`. The model has one kind of value, a list of lists, and no fields, closures, maps, texts, `break`,
early `return` or errors. Programs never move a value out of an `inout` parameter and never pass "no region" as a region,
because Gijk has no words for either. `tests/test_regions.cpp` covers the rest by hand.
