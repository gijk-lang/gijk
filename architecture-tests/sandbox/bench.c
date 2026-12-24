/* Native zlib against the same zlib in a wasm2c sandbox: speed, call cost, and one planted bug. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "wasm-rt.h"
#include "wasm-rt-exceptions.h"
#include "wasm-rt-impl.h"
#include "lib_sb.h"
int z_pack(const unsigned char*,unsigned,unsigned char*,unsigned); int z_unpack(const unsigned char*,unsigned,unsigned char*,unsigned);
int add1(int); void buggy(unsigned char*,long,int);
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
#define N (8u<<20)
static unsigned char in[N],a[N+65536],b[N+65536],c[N];
#define BEST(v,e) do{v=1e9;for(int k=0;k<15;k++){double t=now();e;t=now()-t;if(t<v)v=t;}}while(0)
int main(int argc,char**argv){
  FILE*f=fopen(argv[1],"rb"); size_t n=fread(in,1,N,f); fclose(f); if(n<N) for(size_t i=n;i<N;i++) in[i]=in[i-n];
  wasm_rt_init(); w2c_lib s; double t0=now(); wasm2c_lib_instantiate(&s); double t1=now();
  wasm_rt_memory_t*m=w2c_lib_memory(&s); u32 h=w2c_lib_heap(&s), pi=h, po=h+N+65536;
  int r1,r2; double np,sp,nu,su,cp;
  BEST(np, r1=z_pack(in,N,a,sizeof a));
  BEST(sp, (memcpy(m->data+pi,in,N), r2=w2c_lib_z_pack(&s,pi,N,po,N+65536), memcpy(b,m->data+po,r2)));
  printf("sizes %d %d same=%d\n",r1,r2,r1==r2&&!memcmp(a,b,r1));
  int cn=r1; int u1,u2;
  BEST(nu, u1=z_unpack(a,cn,c,N)); int ok=!memcmp(c,in,N); memset(c,0,N);
  BEST(su, (memcpy(m->data+pi,a,cn), u2=w2c_lib_z_unpack(&s,pi,cn,po,N), memcpy(c,m->data+po,N))); ok&=!memcmp(c,in,N);
  BEST(cp, (memcpy(m->data+pi,a,cn), memcpy(c,m->data+po,N)));
  printf("compress   native %.1f ms  sandbox %.1f ms  %+.0f%%\n",np,sp,(sp/np-1)*100);
  printf("decompress native %.1f ms  sandbox %.1f ms  %+.0f%% (copying is %.1f ms of it) ok=%d\n",nu,su,(su/nu-1)*100,cp,ok);
  int (*volatile fn)(int)=add1; u32 (*volatile fs)(w2c_lib*,u32)=w2c_lib_add1; int x=0; double cn1,cs1;
  BEST(cn1, for(int i=0;i<50000000;i++) x=fn(x)); BEST(cs1, for(int i=0;i<50000000;i++) x=fs(&s,x));
  printf("empty call native %.2f ns  sandbox %.2f ns  (start sandbox %.2f ms) %d\n",cn1/50,cs1/50,t1-t0,x&1);
  /* planted bug: write far past a buffer */
  volatile unsigned char*buf=malloc(64),*victim=malloc(1<<20); long d=victim-buf; victim[0]=7;
  buggy((unsigned char*)buf,d,66); printf("native bug:  host byte 7 became %d\n",victim[0]);
  /* 200,000 random bad writes inside the sandbox; every host byte must stay the same */
  victim[0]=7; memcpy(c,in,N); volatile unsigned long hits=0,traps=0; volatile unsigned rnd=1;
  for(volatile int i=0;i<200000;i++){ rnd=rnd*1664525u+1013904223u; u32 at=i%2?rnd:rnd>>7;
    if(!wasm_rt_impl_try()){ w2c_lib_buggy(&s,0,at,66); hits++; } else traps++; }
  printf("sandbox bug: host byte still %d, host arrays unchanged=%d; %lu bad writes stayed inside, %lu stopped the call\n",victim[0],!memcmp(c,in,N)&&!memcmp(a,b,r1),hits,traps);
  wasm2c_lib_free(&s); wasm2c_lib_instantiate(&s); printf("fresh sandbox works: add1(1)=%u\n",w2c_lib_add1(&s,1));
}
