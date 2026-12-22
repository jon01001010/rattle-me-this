/* Answers of NEos's clamp rules for 87,040 calls, and of its depth limit. clamps.rt prints ours, and the two have to be equal. */
#include <stdio.h>
#include <stdint.h>
#define K_DOMAIN_NOBODY 0u
#define K_DOMAIN_NONE 0xFFFFFFFFu
#define K_DOMAIN_ALL 0xFFFFFFFEu
#define K_SHARE_MAX 8
#define K_RATE 6
#define K_MAX_DEPTH 32
#define K_FOREIGN_BUDGET 1000
#define K_OK 0
#define K_ERR_BAD_ARGS -1
#define K_ERR_REFUSED -11
#define K_ERR_OOM -9
#include "gate_core.h"
/* the order of kernel.c's account(), for a module of the system */
int main(void){ uint32_t secs[]={5,5,5,5,6,6,9,9,9,9,9,15,15,21,21,21,21}; int bud[]={0,1,2,3,1000};
 for(int l=0;l<4;l++)for(int b=0;b<5;b++)for(int p=0;p<256;p++){ krate r={0};
  for(int i=0;i<17;i++){ int w=(p>>(i%4))&1, on=(p>>(4+i%4))&1, a=0;
   if(gate_rate(0,l,bud[b],&r,secs[i])==2)a=1; else if(l>=2&&w)a=2; else if(l>=3&&!on)a=3;
   else {rate_roll(&r,secs[i]); r.n[secs[i]%K_RATE]++;}
   putchar('0'+a);} putchar('\n');}
 int d=0; void*path[32]; for(int i=0;i<40;i++) putchar(gate_depth_enter(&d,path,0)==0?'y':'n'); gate_depth_leave(&d); printf(" %d\n",d);}
