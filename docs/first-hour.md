# Your first hour with Gijk

You need no knowledge of memory, pointers or C for this page.

## Install

Gijk makes programs with the help of a C compiler. On Ubuntu, this installs what you need and builds Gijk:

```sh
sudo apt install git cmake ninja-build clang
git clone https://github.com/gijk-lang/gijk
cd gijk
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target gijk
export PATH="$PWD/build:$PATH"
```

On a Mac, `xcode-select --install` gives you the C compiler. Gijk needs clang 18 or gcc 13, or something newer.

## Say hello

Write this in a file with the name `hello.gijk`:

```gijk
// hello.gijk
pub fn main():
    let name = "Ada"
    print("Hello, {name}!")
    for i in 1..4:
        print("{i} times {i} is {i * i}")
```

Then run it:

```text
$ gijk run hello.gijk
Hello, Ada!
1 times 1 is 1
2 times 2 is 4
3 times 3 is 9
```

A program starts in `pub fn main()`. `let` gives a value a name. `{ }` inside a text shows a value. `1..4` counts 1, 2, 3.

## Count words

Put some text in `book.txt`:

```text
book.txt:
the cat and the dog
and the bird
```

This program counts how often each word is there:

```gijk
// words.gijk
import std.fs

fn count_words(path) -> Map<String, i64> ! FileError:
    var counts = Map<String, i64>.new()
    let text = try fs.read_text(path)
    for line in text.lines():
        for word in line.split():
            counts.add(word, 1)
    return counts

pub fn main() -> void ! FileError:
    for (word, n) in try count_words("book.txt"):
        if n > 1:
            print("{word}: {n}")
```

```text
$ gijk run words.gijk
the: 3
and: 2
```

What is new here:

- `var` is a name whose value can change. `let` is one that stays.
- `Map<String, i64>` finds a whole number for a text. `counts.add(word, 1)` adds 1, and starts at 0 for a new word.
- `! FileError` says that the function can fail, because a file may be missing.
- `try` goes on with the text of the file. When there is an error, it leaves the function and passes the error on.

## Your own type

A `struct` puts values together. A function inside it can be called with a dot:

```gijk
// account.gijk
struct Account:
    owner: String
    cents: i64 = 0

    fn put_in(self: inout Account, cents: i64):
        self.cents += cents

    fn show(self):
        print("{self.owner} has {self.cents} cents")

pub fn main():
    var a = Account.{ owner: "Ada" }
    a.put_in(250)
    a.put_in(50)
    a.show()
```

```text
$ gijk run account.gijk
Ada has 300 cents
```

`self` is the account itself. A function that changes it says so with `inout`.

## When something goes wrong

An `enum` lists what can happen. Here it is what can go wrong:

```gijk
// pay.gijk
enum PayError:
    TooLittle(missing: i64)

fn pay(have: i64, price: i64) -> i64 ! PayError:
    if have < price:
        return PayError.TooLittle(price - have)
    return have - price

pub fn main() -> void ! PayError:
    let rest = pay(100, 130) catch 0
    print("rest: {rest}")

    let again = pay(100, 130) catch |e|:
        match e:
            TooLittle(missing) -> print("{missing} cents are missing")
        return
    print("never here: {again}")
```

```text
$ gijk run pay.gijk
rest: 0
30 cents are missing
```

You choose: `try` passes an error on, `catch 0` uses another value, and `catch |e|:` looks at the error. Forgetting all
three is a mistake that Gijk shows before the program runs.

In a small script, write `! Error`. Every other error fits in it:

```gijk
// script.gijk
import std.fs

pub fn main() -> void ! Error:
    let text = try fs.read_text("missing.txt")
    print("{text}")
```

```text
$ gijk run script.gijk
error: FileError.NotFound(path: "missing.txt")
```

## Mistakes

Gijk looks at the whole program first. Every message shows the place and says what to do:

```gijk
// typo.gijk
pub fn main():
    let price = 5
    print("{prize}")
```

```text
$ gijk run typo.gijk
error[E0202]: the name `prize` is not known here
  --> typo.gijk:4:13
   |
 4 |     print("{prize}")
   |             ^^^^^ did you mean `price`?
   = help: write it like this: `print("{price}")`
```

Some mistakes only show up while the program runs. Then it stops, and says where:

```gijk
// list.gijk
pub fn main():
    let days = ["Mon", "Tue", "Wed"]
    for i in 0..4:
        print("{days[i]}")
```

```text
$ gijk run list.gijk
Mon
Tue
Wed
stopped: the index is 3, but there are only 3 items
  --> list.gijk:5
```

A number that gets too large for its type and a division by zero stop the program in the same way.

## Next

- `gijk build words.gijk` makes a program `words` that runs without Gijk.
- `gijk fmt` puts your files in the standard layout.
- `gijk check words.gijk` looks for mistakes without running anything.
- `tests/run/` has 50 small programs to read and change.
