# Gijk

**Python-level ease when you want speed of thought. C/Rust bare-metal control when you want speed of silicon. Zero garbage collection, zero lifetime annotations (`'a`), and zero forced ceremony.**

Gijk is a fast, memory-safe systems and programming language compiling ahead-of-time to native binaries (via C23 and LLVM) and standalone WebAssembly (`wasm32`). Write clean, readable code using either Python-style `:` indentation or C-style `{ }` braces—and drop down to `@baremetal` hardware control whenever you need it.

**New here?** [Your first hour with Gijk](docs/first-hour.md) works today. The rest of this page shows where Gijk is going;
[STATUS.md](STATUS.md) lists what already works.

---

## Quick Taste (`hello.gijk`)

```gijk
import std.io

// Private helper: parameter types inferred automatically from call sites
fn scale_and_sum(nums, factor):
    // Fuses at compile time into a single zero-allocation loop
    return nums.filter(|x| x > 0.0).map(|x| x * factor).sum()

pub fn main():
    region scratch:
        var data = List<f32>.new() using scratch
        data.append(10.0)
        data.append(25.0)
        print("Result: {scale_and_sum(view data, 2.0)}")
```

---

## Six Domains, One Language (Zero-Grammar-Bloat Architecture)

Gijk keeps its core language minimal, deterministic, and domain-agnostic while delegating heavy domain ecosystems to **zero-cost C FFI (`@c_import`)**:

| Domain | Native Gijk Core | Zero-Cost C FFI Ecosystem |
| :--- | :--- | :--- |
| **Core Execution & Memory** | Lexical `region` arenas, bounds-checked slices, SIMD intrinsics, `@baremetal` | OS virtual memory APIs & custom allocators |
| **AI / ML & Heavy Compute** | Tensor slicing, Rule-3 `noalias` SIMD auto-vectorization | CUDA, cuDNN, OpenBLAS, ONNX Runtime, `llama.cpp` |
| **Web & Networking** | Sequential `! Async` I/O (no `async`/`await` coloring), `parallel` blocks, `wasm32` | OpenSSL / mbedTLS, `libcurl`, HTTP/3 & QUIC |
| **Scripting & Ergonomics** | Dual `:`-indent / `{ }` blocks, private `fn` inference, bytecode `comptime` | SQLite, `zstd`, `cJSON`, PCRE2 |
| **GUI / Audio / Graphics** | Zero hidden allocations, zero GC pauses, `StackRegion<N>` | Vulkan, OpenGL, Win32 / Wayland / Cocoa, CoreAudio |
| **Mobile (Android & iOS)** | Native ARM64 compilation, zero runtime bloat | Android NDK (`jni.h`, Vulkan) & iOS Metal / Swift bridges |

---

## Why Gijk?
- **Zero GC & Zero Lifetime Annotations:** Lexical `region` arenas, second-class `view`/`inout` references, generational `Handle<T, r>` pools, and 5 compile-time escape rules eliminate use-after-free and data races without borrow-checker friction.
- **Data-Oriented Value Types:** Contiguous `struct`s, dot-receiver `inout` sugar (`items.append(42)`), and call-site checked `contract`s deliver clean ergonomics without vtable or heap overhead.
- **No `async`/`await` Coloring:** Write plain sequential I/O code; Gijk's algebraic effect solver and `parallel` blocks handle multi-core concurrency safely at compile time.

---

## License
Licensed under **Apache-2.0 WITH LLVM-exception** (`LICENSE`).
