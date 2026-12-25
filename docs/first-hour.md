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

## Ask the user

`io.ask` shows a question and gives the line that the user types. That is always text. `parse<i64>()` turns it into a whole
number:

```gijk
// guess.gijk
import std.io
import std.random

pub fn main() -> void ! Error:
    let secret = random.between(1, 100)
    print("I have a number from 1 to 100.")
    while true:
        let answer = try io.ask("Your guess: ")
        let guess = answer.parse<i64>() catch |e|:
            print("{e}. Try again.")
            continue
        if guess < secret:
            print("It is larger.")
        else if guess > secret:
            print("It is smaller.")
        else:
            print("Yes, it is {secret}!")
            break
```

<!-- The test types: fifty, 50, 30, 37. It puts 37 in place of random.between(1, 100). -->

```text
$ gijk run guess.gijk
I have a number from 1 to 100.
Your guess: fifty
"fifty" is not a number. Try again.
Your guess: 50
It is smaller.
Your guess: 30
It is larger.
Your guess: 37
Yes, it is 37!
```

People mistype things, so `parse` can fail, and Gijk does not let you forget it. Here `catch` shows the message and
`continue` asks again.

## A small calculator

`f64` is a number that may have a point. A function with `! Error` can fail in every way, also with a message of your own:

```gijk
// calculator.gijk
import std.io

fn calculate(left: str, sign: str, right: str) -> f64 ! Error:
    let a = try left.parse<f64>()
    let b = try right.parse<f64>()
    match sign:
        "+":
            return a + b
        "-":
            return a - b
        "*":
            return a * b
        "/":
            return a / b
        _:
            return Error.{ message: "I only know + - * and /" }

pub fn main() -> void ! Error:
    print("Write something like 3 * 4. An empty line is the end.")
    while true:
        let line = try io.ask("> ")
        var words = List<String>.new()
        for word in line.split():
            words.append(word.copy())
        if words.len == 0:
            break
        if words.len != 3:
            print("I need a number, a sign and a number, with spaces between them.")
            continue
        let result = calculate(words[0], words[1], words[2]) catch |e|:
            print("{e}")
            continue
        print("{result} or about {result.fixed(2)}")
```

<!-- The test types: 3 * 4, 2 / 3, 2+3, 2 ^ 3, two * 3, and an empty line. -->

```text
$ gijk run calculator.gijk
Write something like 3 * 4. An empty line is the end.
> 3 * 4
12.0 or about 12.00
> 2 / 3
0.6666666666666666 or about 0.67
> 2+3
I need a number, a sign and a number, with spaces between them.
> 2 ^ 3
I only know + - * and /
> two * 3
"two" is not a number
> 
```

`io.read_line()` reads the next line without a question, and gives `none` at the end. It also reads what another program
sends, as in `gijk run count.gijk < book.txt`. `process.args()` from `std.process` gives the words after the file name, as in
`gijk run hello.gijk Ada`.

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

- [Test your own code](testing.md) with `gijk test`.
- `gijk build words.gijk` makes a program `words` that runs without Gijk.
- `gijk fmt` puts your files in the standard layout.
- `gijk check words.gijk` looks for mistakes without running anything.
- `tests/run/` has 52 small programs to read and change.
