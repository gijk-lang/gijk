// Gijk functions that each stand for one instruction, as the C output would write them, against hand-written assembly.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <immintrin.h>
typedef unsigned long long u64;
#define NI __attribute__((noinline))
#define ASM __attribute__((naked,noinline))
// 1. big-number addition, 64 limbs: arch.add_carry
NI u64 gijk_add(u64*restrict r,const u64*restrict a,const u64*restrict b){ unsigned char c=0;
  for(int i=0;i<64;i+=8){ c=_addcarry_u64(c,a[i],b[i],r+i); c=_addcarry_u64(c,a[i+1],b[i+1],r+i+1); c=_addcarry_u64(c,a[i+2],b[i+2],r+i+2); c=_addcarry_u64(c,a[i+3],b[i+3],r+i+3);
    c=_addcarry_u64(c,a[i+4],b[i+4],r+i+4); c=_addcarry_u64(c,a[i+5],b[i+5],r+i+5); c=_addcarry_u64(c,a[i+6],b[i+6],r+i+6); c=_addcarry_u64(c,a[i+7],b[i+7],r+i+7); } return c; }
ASM u64 asm_add(u64*r,const u64*a,const u64*b){ __asm__(" mov $8,%ecx\n xor %eax,%eax\n .p2align 4\n1:\n"
#define L(o) " mov " #o "(%rsi),%rax\n adc " #o "(%rdx),%rax\n mov %rax," #o "(%rdi)\n"
 L(0) L(8) L(16) L(24) L(32) L(40) L(48) L(56)
 " lea 64(%rsi),%rsi\n lea 64(%rdx),%rdx\n lea 64(%rdi),%rdi\n dec %ecx\n jnz 1b\n setc %al\n movzbl %al,%eax\n ret"); }
// 2. CRC-32C: arch.crc32c
NI u64 gijk_crc(const u64*p,size_t n){ u64 c=~0u; for(size_t i=0;i<n;i++) c=_mm_crc32_u64(c,p[i]); return c; }
ASM u64 asm_crc(const u64*p,size_t n){ __asm__(" mov $0xffffffff,%eax\n lea (%rdi,%rsi,8),%rdx\n .p2align 4\n1: crc32q (%rdi),%rax\n add $8,%rdi\n cmp %rdx,%rdi\n jne 1b\n ret"); }
// 3. bit counting: arch.popcount
NI u64 gijk_pop(const u64*p,size_t n){ u64 a=0,b=0,c=0,d=0; for(size_t i=0;i<n;i+=4){ a+=_mm_popcnt_u64(p[i]); b+=_mm_popcnt_u64(p[i+1]); c+=_mm_popcnt_u64(p[i+2]); d+=_mm_popcnt_u64(p[i+3]); } return a+b+c+d; }
ASM u64 asm_pop(const u64*p,size_t n){ __asm__(" push %rbx\n xor %eax,%eax\n xor %ecx,%ecx\n xor %edx,%edx\n xor %r8d,%r8d\n lea (%rdi,%rsi,8),%rsi\n .p2align 4\n1:"
 " popcntq (%rdi),%r9\n add %r9,%rax\n popcntq 8(%rdi),%r10\n add %r10,%rcx\n popcntq 16(%rdi),%r11\n add %r11,%rdx\n popcntq 24(%rdi),%rbx\n add %rbx,%r8\n"
 " add $32,%rdi\n cmp %rsi,%rdi\n jne 1b\n add %rcx,%rax\n add %rdx,%rax\n add %r8,%rax\n pop %rbx\n ret"); }
static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
#define T(name,reps,G,A) { double g=1e9,a=1e9; for(int r=0;r<25;r++){ double q=now(); for(int k=0;k<reps;k++){__asm__ volatile("":::"memory");v=G;} q=now()-q; if(q<g)g=q; \
  q=now(); for(int k=0;k<reps;k++){__asm__ volatile("":::"memory");v=A;} q=now()-q; if(q<a)a=q; } printf("%-12s Gijk-style %.2f ms   assembly %.2f ms   %+.0f%%\n",name,g,a,(g/a-1)*100); }
int main(){ static u64 x[4096],y[4096],r1[64],r2[64]; u64 s=1; for(int i=0;i<4096;i++){ s=s*6364136223846793005ull+1442695040888963407ull; x[i]=s; y[i]=~s+(i&1);} volatile u64 v;
  u64 c1=gijk_add(r1,x,y),c2=asm_add(r2,x,y);
  printf("same results: %d %d %d\n",c1==c2&&!memcmp(r1,r2,sizeof r1),gijk_crc(x,4096)==asm_crc(x,4096),gijk_pop(x,4096)==asm_pop(x,4096));
  T("add_carry",400000,gijk_add(r1,x,y),asm_add(r2,x,y)) T("crc32c",1000,gijk_crc(x,4096),asm_crc(x,4096)) T("popcount",4000,gijk_pop(x,4096),asm_pop(x,4096)) }
