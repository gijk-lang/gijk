# Code from other projects

`clang-c/` is the C interface of libclang from LLVM 18, without changes. Its license is Apache-2.0 WITH LLVM-exception, as
for Gijk. gijk needs only these declarations to be built. It loads the library itself when a program uses `@c_import`.
