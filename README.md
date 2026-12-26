# Gijk

A small, memory-safe language that reads like Python and makes fast native programs.

```gijk
// shop.gijk
struct Item:
    name: String
    price: f64
    count: i64

    fn total(self) -> f64:
        return self.price * f64(self.count)

enum OrderError:
    Empty
    Missing(name: String)

// Adds up an order. The compiler makes sure that nobody forgets the errors.
fn price_of(order: view List<Item>, stock: view Map<String, i64>) -> f64 ! OrderError:
    if order.len == 0:
        return OrderError.Empty
    var sum = 0.0
    for item in order:
        let left = stock.get(item.name) ?? 0
        if left < item.count:
            return OrderError.Missing(item.name.copy())
        sum += item.total()
    return sum

pub fn main() -> void ! OrderError:
    var stock = Map<String, i64>.new()
    stock.insert("tea", 10)
    stock.insert("cup", 1)

    var order = [Item.{ name: "tea", price: 2.5, count: 4 }]
    print("{order.len} item: {try price_of(order, stock)}")

    order.append(Item.{ name: "cup", price: 8.0, count: 2 })
    let sum = price_of(order, stock) catch |e|:
        print("no sale: {e}")
        return
    print("{sum}")
```

```text
$ gijk run shop.gijk
1 item: 10.0
no sale: OrderError.Missing(name: "cup")
```

- **No garbage collector, and nothing to free by hand.** A value goes away when its owner does. The compiler refuses programs
  that could use memory after that, and says in plain words what to change. You write no lifetimes.
- **Errors are values.** `T ! E` in the first line of a function says what can go wrong, and the caller handles it with `try` or `catch`.
- **Mistakes stop, they never go wrong silently.** An index that is too large, or a number that no longer fits, ends the
  program with a message and the line.
- **Works with C.** Gijk uses C libraries with `@c_import`, and C programs use Gijk code with `gijk build --lib`.
- **Small.** The whole language has 35 reserved words.

The core of the memory rules has a [machine-checked proof](proofs/). The compiler itself is tested against it, not proved.

**This is version 0.1.0-dev, before the first release.** The library is small, and the language can still change. Please don't use it
for anything important. [STATUS.md](STATUS.md) lists what works and what does not.

## Install

Gijk needs a C compiler, clang 18 or gcc 13 or newer. When it finds none, it tells you what to type on your system.

There is no release yet. Version 0.1 comes in the last phase, after new users have tried Gijk. Until then, build it from the source. You need CMake and a C++20 compiler. On Ubuntu:

```
sudo apt install git cmake ninja-build clang
git clone https://github.com/gijk-lang/gijk
cd gijk
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build
cmake --install build --prefix ~/.local
```

The last line puts `gijk` and `gijk-lsp` into `~/.local/bin`. When `gijk --version` is not found after that, open a new terminal, or type
`export PATH="$HOME/.local/bin:$PATH"`.

## Go on

- [Your first hour with Gijk](docs/first-hour.md)
- [Test your own code](docs/testing.md)
- [Gijk in VS Code and other editors](docs/editors.md)
- [Use a C library from Gijk](docs/c-import.md), and [use Gijk from C and C++](docs/c-library.md)
- [A C program with a parser in Gijk](docs/case-study-1.md), with all measurements
- [SPEC.md](SPEC.md), the whole language, and [DECISIONS.md](DECISIONS.md), the reasons behind it
- [CONTRIBUTING.md](CONTRIBUTING.md)

## License

Apache-2.0 WITH LLVM-exception, see [LICENSE](LICENSE).
