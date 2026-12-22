/* 3,000 calls through NEos's bridge, bridge_core.h. bridges.rt sends the same calls through ours, and the two have to print the same.
   The bridge never starts at 0, as in tests/cbmc/bridge.c: to NEos that address means that nothing was copied. */
#include <stdio.h>
#include <string.h>
#include "bridge_core.h"
#define CALLEE 20000u
#define PAGE 65536u
#define WINDOW 9000u
typedef struct { uint8_t* m; uint32_t n; } mem;
static int rd(void* c, uint32_t a, uint8_t* o, uint32_t n){ mem* m=c; if(a>m->n||n>m->n-a)return 1; memcpy(o,m->m+a,n); return 0; }
static int wr(void* c, uint32_t a, const uint8_t* s, uint32_t n){ mem* m=c; if(a>m->n||n>m->n-a)return 1; memcpy(m->m+a,s,n); return 0; }
static uint64_t seed=1; static uint32_t r(uint32_t n){ seed=(seed*1103515245u+12345u)%2147483648u; return (uint32_t)(seed>>8)%n; }
static uint64_t hash(uint64_t h, uint32_t v){ return (h*31+v)%4294967291u; }
static uint8_t caller[PAGE], callee[PAGE]; static bridge_core j;
int main(void){ uint32_t used=0; int refused=0, cuts=0;
 for(uint32_t c=0;c<3000;c++){
  uint32_t w=r(2)==0?0:PAGE-WINDOW, size=r(4)==0?r(60):WINDOW, zeros=r(3)==0?5000:r(400)+1; for(uint32_t i=0;i<size;i++) caller[w+i]=r(zeros)==0?0:r(256);
  uint32_t n=r(9), s=0,b=0,o=0; int32_t args[16]; int length=0;
  for(uint32_t i=0;i<n;i++){ uint32_t k=length?0:r(4); if(k==1)s|=1u<<i; if(k==2)b|=1u<<i; if(k==3)o|=1u<<i;
   uint32_t v; if(length){ uint32_t l=r(8); v=l==0?0:l==1?4096+r(3):l==2?2147483647u+r(3):l==3?r(9000):r(300); }
   else v=r(30)==0?4294967295u-r(5000):w+r(size+size/8+1);
   args[i]=(int32_t)v; length=k>=2; }
  uint32_t base=1+r(100), top=base+16384+r(3000); if(r(50)==0) used=r(30000); int has=r(8)!=0;
  mem from={caller,PAGE}, to={callee,PAGE}; int cut=0;
  if(bridge_collect(&j,args,(int)n,s,b,o,rd,&from,&cut)){ printf("refused\n"); refused++; continue; }
  cuts+=cut; bridge_put(&j,args,(int)n,has,has?&used:NULL,base,top,wr,&to);
  uint32_t total=0; for(int i=0;i<j.n;i++) total+=j.len[i];
  uint64_t ha=7,hm=7,hc=7; for(uint32_t i=0;i<n;i++) ha=hash(ha,(uint32_t)args[i]); for(uint32_t i=0;i<CALLEE;i++) hm=hash(hm,callee[i]);
  if(has){ for(uint32_t i=used-total;i<used;i++) callee[i]=(uint8_t)(callee[i]*3+c); bridge_take(&j,rd,&to); bridge_give(&j,wr,&from); }
  for(uint32_t i=0;i<WINDOW;i++) hc=hash(hc,caller[w+i]);
  printf("%d %u %u %u %u %u %d\n",j.n,total,used,(uint32_t)ha,(uint32_t)hm,(uint32_t)hc,cut);
 }
 uint64_t h=7; for(uint32_t i=0;i<PAGE;i++) h=hash(hash(h,caller[i]),callee[i]); printf("%u\n",(uint32_t)h);
 fprintf(stderr,"%d refused, %d cut\n",refused,cuts); }
