Small tests behind the Gijk architecture decision. Compiled with clang 18.1.3 and gcc 13.3.0 on x86_64.
a.c   which loops clang vectorizes:  clang -std=c23 -O3 -mavx2 -Rpass=loop-vectorize -Rpass-missed=loop-vectorize -c a.c
ct.c  branch-free source becoming a branch:  clang --target=riscv64 -march=rv64gc -ffreestanding -O2 -S ct.c -o -
as.c  the ct_select_u64 asm from the assembly plan, as written and fixed:  gcc -O0 as.c && ./a.out
ov.c  cost of overflow traps and strict float order:  clang -std=gnu23 -O3 -mavx2 ov.c && ./a.out
region_hole.c  use-after-region the five rules accept:  gcc -g -fsanitize=address region_hole.c && ./a.out
vec.c  vectors against hand-written AVX2 assembly:  clang -std=gnu23 -O3 -mavx2 -mfma vec.c && ./a.out
boot.c + link.ld  kernel with no .s file, and the interrupt stub test:
  clang -std=gnu23 -O2 -ffreestanding -fno-pic -mno-red-zone -mgeneral-regs-only -nostdlib -static -fuse-ld=lld -Wl,-T,link.ld -Wl,--build-id=none boot.c -o kernel.elf
  qemu-system-x86_64 -kernel kernel.elf -display none -serial stdio -no-reboot -device isa-debug-exit,iobase=0xf4,iosize=1 -m 64 -cpu max
arch.c  instruction functions against hand-written assembly:
  clang -fno-vectorize -fno-slp-vectorize -O3 -mavx2 -madx -msse4.2 -mpopcnt arch.c && ./a.out
  Without the two -fno flags clang swaps the bit-counting instruction, and that test becomes slower than assembly.
kernel.c + hw.h + link.ld  the same kernel with no assembly in kernel.c (hw.h stands for std.hw): use the boot.c commands with kernel.c
sandbox/  zlib in a WebAssembly sandbox. Needs clang, wasm-ld, the wabt package (wasm2c) and zlib 1.3.1 unpacked in sandbox/:
  Z=$(ls zlib-1.3.1/{adler32,crc32,deflate,inflate,inffast,inftrees,trees,zutil}.c); W=/usr/share/wabt/wasm2c
  clang --target=wasm32 -O3 -DZ_SOLO -mbulk-memory -ffreestanding -nostdlib -w -Wl,--no-entry -Wl,--initial-memory=33554432 -Wl,-z,stack-size=65536 -Wl,--stack-first lib.c $Z -o lib.wasm
  wasm2c lib.wasm -n lib -o lib_sb.c
  clang -O3 -w -fno-optimize-sibling-calls -frounding-math -DZ_SOLO -DWASM_RT_MEMCHECK_GUARD_PAGES=1 -I$W -I. bench.c lib.c lib_sb.c $Z $W/wasm-rt-impl.c $W/wasm-rt-exceptions-impl.c -lm -o bench
  ./bench any-large-file
