# Use a C library from Gijk

`@c_import("name.h")` reads a C header, and `extern "C":` lists the functions that you want from it. This belongs to learning
stage 3: most programs never need it.

gijk reads headers with libclang, which comes with clang. If it is missing, `sudo apt install libclang-dev` brings it on Ubuntu.
The variable `GIJK_LIBCLANG` can hold its path when gijk does not find it.

## A first example

zlib comes with a function that makes a number out of data, to find mistakes in a copy of it.

```gijk
// check.gijk
@c_import("zlib.h")
extern "C":
    fn crc32(crc: uLong, buf: rawptr, len: uInt) -> uLong

// crc32 only reads the text, and gets its exact length.
@trusted
fn checksum(text: str) -> uLong:
    return crc32(0, rawptr(view text), uInt(text.len))

pub fn main():
    print(checksum("hello"))
    print("made for zlib {ZLIB_VERNUM >= 4608}")
```

```text
$ gijk run check.gijk -lz
907060870
made for zlib true
```

- The lines of the `extern` block must say the same as the header. When one is wrong, the message shows the right line, and
  `gijk fix` writes it for you.
- The types, enums and constants of the header, such as `uLong` and `ZLIB_VERNUM`, can be used in this file without a list.
- `-lz` names the library, as for clang. `-Lfolder` says where to look for it, and `-Ifolder` where to look for headers.

## Only `@trusted` functions call C

gijk cannot check what C code does with memory. So a function that calls C, takes the address of a value, or reads from an
address must have `@trusted` above it. With this word you promise that nothing can go wrong for any argument that the function
gets. Write the reason in the comment. Everybody else calls your function like any other, and is safe.

```gijk
// wrong.gijk
@c_import("zlib.h")
extern "C":
    fn zlibVersion() -> c_str

pub fn main():
    print(zlibVersion().is_null())
```

```text
$ gijk check wrong.gijk
error[E0342]: only a function with `@trusted` may call `zlibVersion`, a C function
  --> wrong.gijk:7:11
   |
 6 | pub fn main():
   |        ---- note: this function is not `@trusted`
 7 |     print(zlibVersion().is_null())
   |           ^^^^^^^^^^^ gijk cannot check what happens there
   = help: write `@trusted` above `fn`, with a comment that says why it is safe
```

`gijk audit` lists every place of a file where such a promise stands. Its exit code is 1 when a reason is missing.

```text
$ gijk audit check.gijk | head -5
check.gijk:8: checksum
    crc32 only reads the text, and gets its exact length.
    calls C: crc32

1 trusted function, 0 without a reason
```

The lines after these say what gijk leaves out of each header, and why.

## What each type becomes

| C | Gijk |
| --- | --- |
| `int`, `long`, `size_t`, `double`, ... | the number with the same size: `c_int` is `i32`, and `size_t` is `usize`. `long` differs between systems, so use the name in the header, such as `uLong` |
| `const char *` | `c_str` |
| every other pointer | `rawptr`. It is never a `view`: C does not say how long the memory stays |
| a struct | a struct with the same fields. Fields that you leave out are 0 |
| an enum | a number, and one constant for each name |
| `#define LIMIT 16`, `#define NAME "x"` | a constant |

A name that is a word of Gijk gets a `_`: a field `match` in C is `match_` in Gijk.

gijk leaves out unions, bit fields, functions with any number of values such as `printf`, `long double`, and macros with
parameters. `gijk audit` says what and why. When you need one of them, write a small C function around it.

## Addresses and texts

| Gijk | What it does |
| --- | --- |
| `rawptr(view xs)` | the address of the first item of a list, a text, or a value. C may only read it |
| `rawptr(inout x)` | the same, and C may write there |
| `rawptr.null()`, `p.is_null()` | the address of nothing |
| `p.copy_bytes(n)` | a new `List<u8>` with `n` bytes from there |
| `s.text()` | a new `String` from a text of C. It is `none` for null, and when it is not UTF-8 |

- Take an address again for every call. `append` can move a list, and the old address is then wrong.
- A `str` can stand where C wants a `c_str`. C gets a copy with a zero byte at its end, which is gone after the call. When C
  keeps the text for longer, this is not safe. A text with a zero byte inside stops the program.
- For something that C opens and closes, use a struct with `fn drop`. `tests/c_import/sqlite3.gijk` shows this for a database.

## What cannot be done yet

- C cannot call a Gijk function that it gets as a pointer.
- A C library cannot run in a sandbox. It has the same rights as your program, and a mistake in it can do anything.
- The names of a header stay in the file with the `@c_import`. Other files use your own `pub` functions.
