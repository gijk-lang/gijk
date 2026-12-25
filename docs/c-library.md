# Use Gijk from C and C++

A function with `@export_c` can be called from C, from C++, and from every language that can call C. `gijk build --lib`
makes a header and a library from it. This belongs to learning stage 3: programs that are only Gijk never need it.

## A first library

```gijk
// words.gijk
enum CountError:
    // the text has no words
    Empty

// Counts the words of a text. Only spaces stand between words.
@export_c
pub fn count_words(text: str) -> usize ! CountError:
    var words: usize = 0
    for word in text.split(" "):
        if word.len > 0:
            words += 1
    if words == 0:
        return CountError.Empty
    return words

// Makes every number `factor` times as large.
@export_c
pub fn scale(numbers: inout [f64], factor: f64):
    for i in 0..numbers.len:
        numbers[i] *= factor

@export_c
pub fn greet(name: str) -> String:
    return "hello {name}"
```

```c
// main.c
#include "words.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    const char *text = "one two  three";
    size_t words;
    if (count_words(text, strlen(text), &words) == 0) printf("%zu words\n", words);
    if (count_words("", 0, &words) == CountError_Empty) printf("nothing to count\n");

    double numbers[] = {1.5, 2, 4};
    scale(numbers, 3, 10);
    printf("%g %g %g\n", numbers[0], numbers[1], numbers[2]);

    size_t length;
    char *hello = greet("Ada", 3, &length);
    printf("%s\n", hello);
    words_free(hello);

    scale(NULL, 3, 10); // a mistake
}
```

```text
$ gijk build --lib words.gijk
made words.h, words.c, gijk_rt.h, libwords.a, libwords.so
$ clang main.c libwords.a -lm -o main
$ ./main
3 words
nothing to count
15 20 40
hello Ada
stopped: `scale` got a null pointer for `numbers`
  --> words.gijk:19
```

With the shared library, the last two steps are:

```text
$ clang main.c -L. -lwords -Wl,-rpath,. -o main-shared
$ ./main-shared
3 words
nothing to count
15 20 40
hello Ada
stopped: `scale` got a null pointer for `numbers`
  --> words.gijk:19
```

`-o build/words` puts the files into the folder `build`. `--emit-c` makes only the header and the C code, for a build system of
your own: `words.c` needs a compiler that knows C23, such as clang 18 or gcc 13. The header works with C99 and C++11.

| System | static library | shared library |
| --- | --- | --- |
| Linux | `libwords.a` | `libwords.so` |
| macOS | `libwords.a` | `libwords.dylib` |
| Windows | `words.lib` | `words.dll`, and `words.dll.lib` to build with it |

## What each type becomes

| Gijk parameter | C parameter |
| --- | --- |
| a number, `bool` | the same: `i32` is `int32_t`, `usize` is `size_t` |
| an enum whose cases have no values | an enum with the same cases. The first one is 1 |
| a struct of these, or of other such structs and arrays | the same struct |
| `str` | `const char *text, size_t text_len`, in UTF-8 |
| `view [T]` | `const T *items, size_t items_len` |
| `inout [T]` | `T *items, size_t items_len` |
| `view T`, `inout T` | `const T *value`, `T *value` |
| `Handle<T>` | `uint64_t` |

| Gijk result | C result |
| --- | --- |
| a number, `bool`, an enum, a struct, a handle | the same as above |
| `str`, `view [T]` | a pointer, and the length in `*result_len`. It points into an argument, or into the program |
| `String`, `List<T>` | new memory, and the length in `*result_len`. Free it with `name_free` |
| `?T` | `bool`, and the value in `*result` |
| `T ! E` | `int32_t`: 0, or the number of the error. The value is in `*result` |

The number of an error is its case in the header, such as `CountError_Empty`. The values inside a case do not reach C, and an
error that is a struct is always 1.

gijk tells you what to write instead when a type has no form in C:

```gijk
// grow.gijk
@export_c
pub fn add_one(numbers: inout List<i64>):
    numbers.append(1)
```

```text
$ gijk build --lib grow.gijk
error[E0330]: `inout List<i64>` has no form in C, so C code cannot call this function
  --> grow.gijk:3:25
   |
 2 | @export_c
   | --------- note: C code can call it because of this
 3 | pub fn add_one(numbers: inout List<i64>):
   |                         ^^^^^^^^^^^^^^^ C cannot make a list of Gijk longer
   = help: write `inout [i64]` to change its items, or return a new `List`
```

## Who owns the memory

- **C owns every argument.** Gijk uses it until the function returns, and never frees it.
- **C owns a new `String` or `List`.** Give it back with `name_free`, never with `free`. A text has a zero byte after its end.
- **Nobody frees a `str` or `view` result.** The header says which argument it points into. It is good for as long as that
  memory stays and does not change.

## What is checked

C cannot promise what the Gijk compiler checks, so every function looks at its arguments first:

- no pointer is null, except one for 0 items;
- every address suits its type, and the length fits in memory;
- text is UTF-8;
- every `bool` and every enum has one of its values, also inside structs and lists;
- memory that the function changes is not also the memory of another argument.

Three things cannot be checked, as in every C library: a length that is larger than the memory behind it, memory that is
freed already, and another thread that changes the memory during the call.

The checks of text, `bool` and enums look at every item. For large arrays that are passed again and again, use numbers.

## When the program stops

A broken rule, and a mistake in Gijk code such as an index that is too large, stop the program with a message and exit code
101. Your C code can do something first:

```c
// hook.c
#include "words.h"

#include <stdio.h>

static void write_log(const GijkTrap *trap) {
    printf("LOG: %s, line %u of %s\n", trap->message, (unsigned)trap->line, trap->file);
    fflush(stdout);
}

int main(void) {
    gijk_set_trap_hook(write_log);
    scale(NULL, 3, 10);
}
```

```text
$ clang hook.c libwords.a -lm -o hook
$ ./hook
LOG: `scale` got a null pointer for `numbers`, line 19 of words.gijk
```

- Set the hook before other threads use the library.
- The program ends when the hook returns. Do not leave it with `longjmp` or a C++ exception: values that Gijk was changing
  would stay half changed.
- All Gijk libraries of a program share one hook. On Windows every DLL has its own, so set it for each.
- A function that calls itself without end is not caught inside a library: the program ends as a C program does.
- A mistake in your own C code can still do anything. `gijk build --lib --sanitize` and `-fsanitize=address,undefined` for your
  own files help to find it.

Several threads can call a library at the same time, as long as they do not share memory that a function changes.
