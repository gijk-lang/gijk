// Stands for std.hw and @entry: the compiler ships this, the user never sees it.
#pragma once
#include <stdint.h>
#define NAKED __attribute__((naked, used))
typedef uint64_t u64; typedef uint32_t u32; typedef uint16_t u16; typedef uint8_t u8;
__attribute__((section(".note.pvh"), used, aligned(4)))
static const struct { u32 n, d, t; char name[4]; u32 desc; } note = {4, 4, 18, "Xen", 0x100000};
static u64 pml4[512] __attribute__((aligned(4096), used)), pdpt[512] __attribute__((aligned(4096), used));
static u8 stack[65536] __attribute__((aligned(16), used));
static const u64 gdt[3] __attribute__((used)) = {0, 0x00af9a000000ffff, 0x00af92000000ffff};
static struct __attribute__((packed)) { u16 lim; u32 base; } gdtr __attribute__((used)) = {23, 0};
void kmain(void);

__attribute__((section(".entry"))) NAKED void entry(void) {
  __asm__(".code32\n cli\n movl $stack+65536, %esp\n"
    " movl $pdpt+3, pml4\n movl $0x83, pdpt\n"            // identity map, one 1 GiB page
    " movl $pml4, %eax\n movl %eax, %cr3\n"
    " movl %cr4, %eax\n orl $0x620, %eax\n movl %eax, %cr4\n" // PAE + SSE
    " movl $0xC0000080, %ecx\n rdmsr\n orl $0x100, %eax\n wrmsr\n"
    " movl %cr0, %eax\n andl $~4, %eax\n orl $0x80000003, %eax\n movl %eax, %cr0\n"
    " movl $gdt, gdtr+2\n lgdt gdtr\n ljmp $8, $1f\n"
    ".code64\n1: movl $16, %eax\n movl %eax, %ds\n movl %eax, %ss\n movl %eax, %es\n call kmain\n2: hlt\n jmp 2b");
}
static inline void hw_out8(u16 p, u8 v){ __asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p)); }
struct frame { u64 ip, cs, flags, sp, ss; };
#define INTERRUPT __attribute__((interrupt))
static struct __attribute__((packed)) { u16 lo, sel; u8 ist, type; u16 mid; u32 hi, z; } idt[256] __attribute__((aligned(16)));
static void gate(int v, void (*f)(struct frame*)) { u64 a=(u64)f;
  idt[v].lo=a; idt[v].sel=8; idt[v].type=0x8e; idt[v].mid=a>>16; idt[v].hi=a>>32; }

static inline void hw_interrupts_off(void){ __asm__ volatile("cli":::"memory"); }
static inline void hw_interrupts_on(void){ __asm__ volatile("sti":::"memory"); }
static inline void hw_end_of_interrupt(void){ hw_out8(0x20,0x20); }
static inline void hw_set_handler(int v, void (*f)(struct frame*)){ gate(v,f);
  struct __attribute__((packed)) { u16 l; u64 b; } r = {sizeof idt - 1, (u64)idt}; __asm__ volatile("lidt %0"::"m"(r)); }
static inline void hw_start_timer(int hz){ static const u16 init[][2]={{0x20,0x11},{0xa0,0x11},{0x21,32},{0xa1,40},{0x21,4},{0xa1,2},{0x21,1},{0xa1,1},{0x21,0xfe},{0xa1,0xff}};
  for(int i=0;i<10;i++) hw_out8(init[i][0],init[i][1]); u32 d=1193182/hz; hw_out8(0x43,0x36); hw_out8(0x40,d); hw_out8(0x40,d>>8); }
