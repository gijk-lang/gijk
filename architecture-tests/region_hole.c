// Gijk source this models:
//   fn keep(names: inout List<String>, s: String):   // body has no region, nothing for Rule 2 to compare
//       names.append(s)
//   var names = List<String>.new() using outer
//   region r:
//       let s = format("user {id}") using r
//       keep(inout names, s)
//   print(names[0])                                  // r is gone
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct{char*p;size_t n;}String; typedef struct{String v[4];size_t n;}List;
static void keep(List*names,String s){names->v[names->n++]=s;}
int main(){List names={0};{char*r=malloc(64);String s={r,(size_t)snprintf(r,64,"user %d",7)};keep(&names,s);free(r);}
for(size_t i=0;i<names.v[0].n;i++)putchar(names.v[0].p[i]);putchar(10);}
