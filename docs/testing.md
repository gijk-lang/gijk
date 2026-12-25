# Test your own code

You know how to write a small program from [your first hour](first-hour.md). This page shows how to make sure that it stays
right when you change it.

## A first test

A test is a function that uses your code and says what must come out. Put `@test` above it, in the same file:

```gijk
// prices.gijk
import std.test

fn total(prices: view [f64]) -> f64:
    var sum = 0.0
    for price in prices:
        sum += price
    return sum

@test
fn adds_all_prices():
    test.equal(total([2.5, 3.0, 4.5]), 10.0)

@test
fn nothing_costs_nothing():
    test.equal(total([]), 0.0)

pub fn main():
    print("Total: {total([2.5, 3.0])}")
```

```text
$ gijk test prices.gijk
prices.gijk: 2 passed

2 passed, 0 failed
```

`gijk run prices.gijk` still runs `main`. A normal program has no tests in it, so they make it neither larger nor slower.

## When a test fails

This function forgets that a name can have spaces around it:

```gijk
// names.gijk
import std.test

fn tidy(name: str) -> String:
    return name.lower()

@test
fn small_letters():
    test.equal(tidy("ADA"), "ada")

@test
fn no_spaces():
    test.equal(tidy(" Zoe "), "zoe")
```

```text
$ gijk test names.gijk
names.gijk: 1 of 2 passed
  FAILED no_spaces
    stopped: the texts are not equal
      got:      " zoe "
      expected: "zoe"
      --> names.gijk:13

1 passed, 1 failed
```

The message shows what came, what you expected, and the line of the check. With `name.trim().lower()` both tests pass.

What a test prints is only shown when it fails, so you can put a `print` into it while you search.

## Three checks

- `test.equal(got, want)` for numbers, `bool`, texts and simple enums. Lists cannot be compared yet. You can compare how they
  look: `test.equal("{xs}", "[1, 2, 3]")`.
- `test.is_true(x)` for everything else, such as `test.is_true(names.contains("Ada"))`.
- `test.near(got, want, distance)` for numbers with a decimal point, because `0.1 + 0.2` is not exactly `0.3`:

```gijk
// near.gijk
import std.test

@test
fn adds_tenths():
    test.near(0.1 + 0.2, 0.3, 0.000001)
```

```text
$ gijk test near.gijk
near.gijk: 1 passed

1 passed, 0 failed
```

A failed check ends its test, but not the others. A test also fails when it stops for another reason, such as a wrong index.

## Tests that can go wrong

A test may use `try`. When an error leaves it, it fails and shows the error:

```gijk
// ages.gijk
import std.test

@test
fn reads_an_age() -> void ! Error:
    let age = try "42".parse<i64>()
    test.equal(age, 42)

@test
fn reads_a_word() -> void ! Error:
    let age = try "forty".parse<i64>()
    test.equal(age, 40)
```

```text
$ gijk test ages.gijk
ages.gijk: 1 of 2 passed
  FAILED reads_a_word
    error: "forty" is not a number

1 passed, 1 failed
```

## Choose what to run

- `gijk test` runs every test in this folder and the folders in it.
- `gijk test tools` runs those in the folder `tools`.
- `gijk test price` runs those with `price` in their name, when there is no file or folder `price`.
- `gijk test --sanitize` also looks for mistakes in memory use. This matters when your program calls C code.

Start it in the folder of your main file, so that every `import` is found.

Every test is a program of its own, and several run at the same time. So a test must not count on another one having run
before it, and two tests should not write the same file.

`gijk test` ends with the exit code 0 when everything passed, and with 1 otherwise. Services that test every change of a
project, such as GitHub Actions, understand this without more help.
