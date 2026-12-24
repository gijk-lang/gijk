#include <stddef.h>
#include <stdint.h>
typedef struct{float*p;size_t n;} S; typedef struct{const float*p;size_t n;} V;
#define TRAP() __builtin_trap()
// 1 doc example: dst[i]+=src[i], loop to dst.len, both checked; restrict = Rule 3
void doc_add(float*restrict d,size_t dn,const float*restrict s,size_t sn){
 for(size_t i=0;i<dn;i++){ if(i>=dn)TRAP(); if(i>=sn)TRAP(); d[i]+=s[i]; } }
// 2 fixed: one length check up front
void fix_add(float*restrict d,size_t dn,const float*restrict s,size_t sn){
 if(sn<dn)TRAP(); for(size_t i=0;i<dn;i++){ if(i>=dn)TRAP(); if(i>=sn)TRAP(); d[i]+=s[i]; } }
// 3 no restrict
void alias_add(float*d,size_t dn,const float*s,size_t sn){
 if(sn<dn)TRAP(); for(size_t i=0;i<dn;i++) d[i]+=s[i]; }
// 4 float dot, strict order
float dot(const float*restrict a,const float*restrict b,size_t n){float t=0;for(size_t i=0;i<n;i++)t+=a[i]*b[i];return t;}
// 4b reassoc allowed
float dotr(const float*restrict a,const float*restrict b,size_t n){
#pragma clang fp reassociate(on)
 float t=0;for(size_t i=0;i<n;i++)t+=a[i]*b[i];return t;}
// 5 int sum trap vs wrap
int32_t sumtrap(const int32_t*a,size_t n){int32_t t=0;for(size_t i=0;i<n;i++)if(__builtin_add_overflow(t,a[i],&t))TRAP();return t;}
int32_t sumwrap(const int32_t*a,size_t n){uint32_t t=0;for(size_t i=0;i<n;i++)t+=a[i];return t;}
