/* zlib plus the few entry points a Gijk wrapper would call */
#include "zlib-1.3.1/zlib.h"
#define EXPORT(n) __attribute__((export_name(#n), used))
#ifdef __wasm__
extern unsigned char __heap_base; static unsigned long top;
static unsigned long base(void){ return (unsigned long)&__heap_base; }
#else
static _Alignas(16) unsigned char pool[1<<20]; static unsigned long top;
static unsigned long base(void){ return (unsigned long)pool; }
#endif
/* bump allocator, reset per call: enough for one zlib stream */
static void *za(void *o, unsigned n, unsigned s){ unsigned long p=(base()+top+15)&~15ul; top=p+(unsigned long)n*s-base(); return (void*)p; }
static void zf(void *o, void *p){}
void *memcpy(void*restrict d,const void*restrict s,unsigned long n);
#ifdef __wasm__
void *memcpy(void*restrict d,const void*restrict s,unsigned long n){ unsigned char*a=d;const unsigned char*b=s; __asm__("local.get %0\nlocal.get %1\nlocal.get %2\nmemory.copy 0, 0"::"r"(a),"r"(b),"r"(n):"memory"); return d; }
void *memset(void*d,int c,unsigned long n){ __asm__("local.get %0\nlocal.get %1\nlocal.get %2\nmemory.fill 0"::"r"(d),"r"(c),"r"(n):"memory"); return d; }
#endif
EXPORT(z_pack) int z_pack(const unsigned char*in, unsigned n, unsigned char*out, unsigned cap){
  z_stream s={0}; top=0; s.zalloc=za; s.zfree=zf; if(deflateInit(&s,6)) return -1;
  s.next_in=(unsigned char*)in; s.avail_in=n; s.next_out=out; s.avail_out=cap; int r=deflate(&s,Z_FINISH); return r==Z_STREAM_END?(int)s.total_out:-1; }
EXPORT(z_unpack) int z_unpack(const unsigned char*in, unsigned n, unsigned char*out, unsigned cap){
  z_stream s={0}; top=0; s.zalloc=za; s.zfree=zf; if(inflateInit(&s)) return -1;
  s.next_in=(unsigned char*)in; s.avail_in=n; s.next_out=out; s.avail_out=cap; int r=inflate(&s,Z_FINISH); return r==Z_STREAM_END?(int)s.total_out:-1; }
EXPORT(add1) int add1(int x){ return x+1; }
/* a deliberate bug: no bounds check */
EXPORT(buggy) void buggy(unsigned char*p, long i, int v){ ((volatile unsigned char*)p)[i]=v; }
EXPORT(heap) unsigned long heap(void){ return base()+(1<<20); }
