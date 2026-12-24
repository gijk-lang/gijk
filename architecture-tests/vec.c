// std.simd.dot as Gijk's C output would write it (vec<8, f32>) against hand-written AVX2 assembly.
#include <stddef.h>
#ifdef __x86_64__
#include <stdio.h>
#include <time.h>
#endif
typedef float v8 __attribute__((vector_size(32))); typedef float v8u __attribute__((vector_size(32), aligned(4)));
#pragma clang fp contract(fast)
__attribute__((noinline)) float gijk_dot(const float*restrict a,const float*restrict b,size_t n){
  v8 s0={0},s1={0},s2={0},s3={0}; size_t i=0;
  for(;i+32<=n;i+=32){ s0+=*(const v8u*)(a+i)**(const v8u*)(b+i); s1+=*(const v8u*)(a+i+8)**(const v8u*)(b+i+8);
    s2+=*(const v8u*)(a+i+16)**(const v8u*)(b+i+16); s3+=*(const v8u*)(a+i+24)**(const v8u*)(b+i+24);}
  s0+=s1+s2+s3; float t=0; for(int k=0;k<8;k++)t+=s0[k]; for(;i<n;i++)t+=a[i]*b[i]; return t; }
#ifdef __x86_64__
__attribute__((naked,noinline)) float asm_dot(const float*a,const float*b,size_t n){ // n is a multiple of 32
  __asm__("vxorps %ymm0,%ymm0,%ymm0\n vxorps %ymm1,%ymm1,%ymm1\n vxorps %ymm2,%ymm2,%ymm2\n vxorps %ymm3,%ymm3,%ymm3\n xor %eax,%eax\n .p2align 4\n"
  "1: vmovups (%rdi,%rax,4),%ymm4\n vmovups 32(%rdi,%rax,4),%ymm5\n vmovups 64(%rdi,%rax,4),%ymm6\n vmovups 96(%rdi,%rax,4),%ymm7\n"
  " vfmadd231ps (%rsi,%rax,4),%ymm4,%ymm0\n vfmadd231ps 32(%rsi,%rax,4),%ymm5,%ymm1\n vfmadd231ps 64(%rsi,%rax,4),%ymm6,%ymm2\n vfmadd231ps 96(%rsi,%rax,4),%ymm7,%ymm3\n"
  " add $32,%rax\n cmp %rdx,%rax\n jb 1b\n vaddps %ymm1,%ymm0,%ymm0\n vaddps %ymm3,%ymm2,%ymm2\n vaddps %ymm2,%ymm0,%ymm0\n"
  " vextractf128 $1,%ymm0,%xmm1\n vaddps %xmm1,%xmm0,%xmm0\n vhaddps %xmm0,%xmm0,%xmm0\n vhaddps %xmm0,%xmm0,%xmm0\n vzeroupper\n ret"); }
static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
int main(){ static float x[4096],y[4096]; for(int i=0;i<4096;i++){x[i]=i%5;y[i]=i%3;} volatile float f; 
 printf("same result: %d\n", gijk_dot(x,y,4096)==asm_dot(x,y,4096));
 for(int rep=0;rep<3;rep++){ double b1=1e9,b2=1e9; for(int r=0;r<15;r++){ double q=now(); for(int k=0;k<20000;k++){__asm__ volatile("":::"memory");f=gijk_dot(x,y,4096);} q=now()-q; if(q<b1)b1=q;
  q=now(); for(int k=0;k<20000;k++){__asm__ volatile("":::"memory");f=asm_dot(x,y,4096);} q=now()-q; if(q<b2)b2=q;}
 printf("vec<8,f32> %.2f ms   hand-written assembly %.2f ms\n",b1,b2);} }
#endif
