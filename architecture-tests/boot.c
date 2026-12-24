// What the Gijk C backend would emit for a small kernel. No .s file, no assembler step.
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
static inline void outb(u16 p, u8 v){ __asm__ volatile("outb %0,%1"::"a"(v),"Nd"(p)); }
static void puts_(const char*s){ while(*s) outb(0x3f8,*s++); }
static void putn(u64 n){ char b[21]; int i=20; b[20]=0; do b[--i]='0'+n%10; while(n/=10); puts_(b+i); }

volatile u64 ticks __attribute__((used));
// An ordinary handler: free to use every caller-saved register, as the calling convention allows.
__attribute__((used)) void timer_dispatch(void) {
  ticks = ticks + 1; outb(0x20, 0x20);
  __asm__ volatile("mov $7,%%ecx; mov %%ecx,%%edx; mov %%ecx,%%esi; mov %%ecx,%%r8d; mov %%ecx,%%r9d; mov %%ecx,%%r10d; mov %%ecx,%%r11d"
                   ::: "rcx","rdx","rsi","r8","r9","r10","r11");
}
// The stub exactly as the assembly plan v0.3 has it.
NAKED void isr_plan(void) {
  __asm__("push %rax\n push %rdi\n mov %rsp,%rdi\n call timer_dispatch\n pop %rdi\n pop %rax\n iretq");
}
// What @interrupt should generate: all nine caller-saved registers, stack aligned to 16.
NAKED void isr_fixed(void) {
  __asm__("push %rax\n push %rcx\n push %rdx\n push %rsi\n push %rdi\n push %r8\n push %r9\n push %r10\n push %r11\n"
    " push %rbp\n mov %rsp,%rbp\n and $-16,%rsp\n mov %rbp,%rdi\n call timer_dispatch\n mov %rbp,%rsp\n pop %rbp\n"
    " pop %r11\n pop %r10\n pop %r9\n pop %r8\n pop %rdi\n pop %rsi\n pop %rdx\n pop %rcx\n pop %rax\n iretq");
}
// Holds known values in registers while interrupts fire. Returns 0 if they survive until `until` ticks.
NAKED u64 spin(u64 until) {
  __asm__("mov $11,%ecx\n mov $12,%edx\n mov $13,%esi\n mov $14,%r8d\n mov $15,%r9d\n mov $16,%r10d\n mov $17,%r11d\n"
    "1: cmp $11,%rcx\n jne 2f\n cmp $12,%rdx\n jne 2f\n cmp $13,%rsi\n jne 2f\n cmp $14,%r8\n jne 2f\n"
    " cmp $15,%r9\n jne 2f\n cmp $16,%r10\n jne 2f\n cmp $17,%r11\n jne 2f\n"
    " mov ticks(%rip),%rax\n cmp %rdi,%rax\n jb 1b\n xor %eax,%eax\n ret\n2: mov $1,%eax\n ret");
}
static struct __attribute__((packed)) { u16 lo, sel; u8 ist, type; u16 mid; u32 hi, z; } idt[256] __attribute__((aligned(16)));
static void gate(int v, void (*f)(void)) { u64 a=(u64)f;
  idt[v].lo=a; idt[v].sel=8; idt[v].type=0x8e; idt[v].mid=a>>16; idt[v].hi=a>>32; }
void kmain(void) {
  puts_("booted in 64-bit mode, no .s file\n");
  struct __attribute__((packed)) { u16 l; u64 b; } r = {sizeof idt - 1, (u64)idt};
  outb(0x20,0x11); outb(0xa0,0x11); outb(0x21,32); outb(0xa1,40); outb(0x21,4); outb(0xa1,2);
  outb(0x21,1); outb(0xa1,1); outb(0x21,0xfe); outb(0xa1,0xff);
  outb(0x43,0x36); outb(0x40,0x9c); outb(0x40,0x2e);            // 100 Hz
  for (int k=0;k<2;k++) {
    __asm__ volatile("cli"); gate(32, k ? isr_fixed : isr_plan); ticks=0;
    __asm__ volatile("lidt %0\n sti"::"m"(r));
    u64 bad = spin(50);
    puts_(k ? "corrected @interrupt stub: " : "stub from the plan:        ");
    puts_(bad ? "registers corrupted after tick " : "registers intact after tick "); putn(ticks); puts_("\n");
  }
  __asm__ volatile("cli"); outb(0xf4, 0);
}
