#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <stddef.h>
__attribute__((noinline)) int32_t st(const int32_t*a,size_t n){int32_t t=0;for(size_t i=0;i<n;i++)if(__builtin_add_overflow(t,a[i],&t))__builtin_trap();return t;}
__attribute__((noinline)) int32_t sw(const int32_t*a,size_t n){uint32_t t=0;for(size_t i=0;i<n;i++)t+=a[i];return t;}
__attribute__((noinline)) float ds(const float*restrict a,const float*restrict b,size_t n){float t=0;for(size_t i=0;i<n;i++)t+=a[i]*b[i];return t;}
__attribute__((noinline)) float dr(const float*restrict a,const float*restrict b,size_t n){
#pragma clang fp reassociate(on)
float t=0;for(size_t i=0;i<n;i++)t+=a[i]*b[i];return t;}
static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
#define N 4096
int main(){static int32_t a[N];static float x[N],y[N];for(int i=0;i<N;i++){a[i]=i%7-3;x[i]=i%5;y[i]=i%3;}
volatile long s=0;volatile float f=0;double t;
#define B(n,e) t=1e9;for(int r=0;r<9;r++){double q=now();for(int k=0;k<20000;k++){__asm__ volatile(""::: "memory");e;}q=now()-q;if(q<t)t=q;}printf("%s %.1f ms\n",n,t);
B("int sum, trap on overflow",s+=st(a,N)) B("int sum, wrapping",s+=sw(a,N)) B("f32 dot, strict order",f+=ds(x,y,N)) B("f32 dot, reassociation allowed",f+=dr(x,y,N))}
