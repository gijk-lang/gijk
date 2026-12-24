#include <stdint.h>
// branch-free source, as a local @constant_time check would accept
uint64_t sel(uint64_t m,uint64_t a,uint64_t b){ uint64_t k=-(uint64_t)(m!=0); return (a&k)|(b&~k);}
uint64_t selload(uint64_t m,const uint64_t*a,const uint64_t*b,uint64_t n){uint64_t t=0;uint64_t k=-(uint64_t)(m!=0);for(uint64_t i=0;i<n;i++)t+=(a[i]&k)|(b[i]&~k);return t;}
uint32_t m1(uint32_t bit,uint32_t x){ return x*(bit&1);} 
