/* 60,000 steps of three modules in NEos's module memory, nb_mem_core.h. memories.rt takes the same steps in ours, and the two have to print the same. */
#include "nb_mem_core.h"
#include <stdio.h>
static uint64_t seed=1; static uint32_t r(uint32_t n){ seed=(seed*1103515245u+12345u)%2147483648u; return (uint32_t)(seed>>8)%n; }
static uint64_t hash(uint64_t h, uint32_t v){ return (h*31+v)%4294967291u; }
static nb_program m[3];
static void start(int i){ free(m[i].memory); free(m[i].hi_mem); memset(&m[i],0,sizeof m[i]); m[i].requested_pages=1+(int)r(2); m[i].max_pages=4; ensure_memory(&m[i]); }
int main(void){ uint64_t h=7; int count[6]={0};
 for(int i=0;i<3;i++) start(i);
 for(uint32_t c=0;c<60000;c++){ nb_program* p=&m[r(3)]; uint32_t what=r(1000);
  if(what==0){ start((int)(p-m)); count[0]++; }
  else if(what<8){ int more=(int)r(3), was=(int)(p->mem_max/65536), got=nb_program_mem_grow(p,more); if(got>=0&&got!=was) abort(); h=hash(h,got>=0); count[1+(got>=0)]++; }
  else { uint32_t n=r(20)==0?1+r(6000):1u<<r(3), size=(uint32_t)p->mem_max, a=r(12)==0?size-r(n+8):r(40)==0?0xFFFFFFFFu-r(9):r(4)==0?r(3000):r(size);
   uint8_t* at=MEM_AT(p,a,n); h=hash(h,at!=NULL); count[3+(at!=NULL)+(at&&what>=500)]++;
   if(at){ if(what<500) for(uint32_t i=0;i<n;i++) at[i]=(uint8_t)r(256); else for(uint32_t i=0;i<n;i++) h=hash(h,at[i]); } }
  if(c%1000==999) printf("%u %u\n",c+1,(uint32_t)h);
 }
 /* all bytes of all three */
 for(int i=0;i<3;i++){ h=7; uint32_t size=(uint32_t)m[i].mem_max; for(uint32_t a=0;a<size;a++) h=hash(h,*MEM_AT(&m[i],a,1)); printf("%u %u\n",size/65536,(uint32_t)h); }
 fprintf(stderr,"%d left, %d/%d grew, %d refused, %d written, %d read\n",count[0],count[2],count[1]+count[2],count[3],count[4],count[5]); }
