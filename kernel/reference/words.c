/* NB's whole-number words in NEos's own interpreter, from NB text: 6,304 pairs of values for each word.
   words.rt asks the proven ones the same, and the two have to print the same. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nb_parse.h"
#include "nb_emit_bytecode.h"
#include "nb_interp.h"
static const char* W[]={"add","sub","mul","div","mod","div_u","mod_u","eq","ne","lt","gt","le","ge","lt_u","gt_u","le_u","ge_u","and","or","xor","shl","shr","shr_u"};
static const uint32_t E[]={0,1,2,3,5,7,10,16,31,32,33,63,64,100,255,256,1000,65535,65536,65537,46341,0x7FFFFFFE,0x7FFFFFFF,0x80000000,0x80000001,0x80000002,
 0xFFFF0000,0xFFFFFF00,0xFFFFFFE0,0xFFFFFFF9,0xFFFFFFFD,0xFFFFFFFE,0xFFFFFFFF,0x55555555,0xAAAAAAAA,0x12345678,0x87654321,0x40000000};
#define EN 48
static uint64_t seed=1; static uint32_t r(uint32_t n){ seed=(seed*1103515245u+12345u)%2147483648u; return (uint32_t)(seed>>8)%n; }
static uint32_t any(void){ uint32_t v=r(65536)*65536u+r(65536); return r(3)==0? v>>r(32) : v; }
static uint32_t edge(uint32_t i){ return i<sizeof E/sizeof*E? E[i] : i; }
int main(void){ static char src[8192]; strcpy(src,"// name: words\n// memory: 1\n");
 for(int w=0;w<23;w++) sprintf(src+strlen(src),"export func f%d -> i32\n  param a\n  param b\n  get a\n  get b\n  %s\nend\n",w,W[w]);
 strcat(src,"export func f23 -> i32\n  param a\n  param b\n  get a\n  eqz\nend\n");
 nb_module* m=nb_parse(src,"words"); if(!m||nb_module_error_count(m)) return 1;
 nb_bytecode* bc=nb_emit_bytecode(m,1); nb_program* p=nb_program_link(bc,NULL,0); if(!p) return 1;
 for(int w=0;w<24;w++){ char f[8]; sprintf(f,"f%d",w); uint64_t h=7; int zero=0,large=0; seed=1;
  for(uint32_t c=0;c<EN*EN+4000;c++){ uint32_t a,b; if(c<EN*EN){a=edge(c/EN);b=edge(c%EN);} else {a=any();b=any();}
   int32_t args[2]={(int32_t)a,(int32_t)b}; nb_interp_opts o; memset(&o,0,sizeof o); nb_interp_result x=nb_interp_call(p,f,args,2,&o);
   uint32_t v=(uint32_t)x.value; if(x.trapped){ if(strstr(o.trap_msg,"by zero")){zero++;v=1;} else if(strstr(o.trap_msg,"integer overflow")){large++;v=2;} else return 2; }
   h=(h*31+v)%4294967291u; h=(h*31+(uint32_t)x.trapped)%4294967291u; }
  printf("%s %u %d %d\n",w<23?W[w]:"eqz",(uint32_t)h,zero,large); } }
