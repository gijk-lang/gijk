#include <stdint.h>
#include <stdio.h>
__attribute__((noinline)) uint64_t doc(uint64_t mask,uint64_t a,uint64_t b){uint64_t out=0;
 __asm__ volatile("mov %3,%0\n test %1,%1\n cmovnz %2,%0":"=r"(out):"r"(mask),"r"(a),"r"(b)); return out;}
__attribute__((noinline)) uint64_t fixd(uint64_t mask,uint64_t a,uint64_t b){uint64_t out=0;
 __asm__ volatile("mov %3,%0\n test %1,%1\n cmovnz %2,%0":"=&r"(out):"r"(mask),"r"(a),"r"(b):"cc"); return out;}
int main(){printf("doc(0,11,22)=%lu want 22; doc(1,11,22)=%lu want 11; doc(0,11,0)=%lu\nfixed %lu %lu\n",doc(0,11,22),doc(1,11,22),doc(0,11,0),fixd(0,11,22),fixd(1,11,22));}
