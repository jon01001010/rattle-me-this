/* NEos's own modules in NEos's own interpreter. For each .nb file named on standard input it writes the program to `OUT`, and runs each of
   its functions from the start with three sets of numbers. modules.rt runs `OUT` in the proven machine, and the two have to print the same:
   how it ended, the answer, the steps, and a sum over all of the memory and the globals. Calls out get made-up answers.
   OUT EVERY BROKEN: only each EVERY-th function, and with BROKEN of 1,000 bytes of the bytecode changed at random. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nb_parse.h"
#include "nb_emit_bytecode.h"
#include "nb_interp.h"
#include "nb_interp_priv.h"
#define STEPS 20000
static FILE* out; static void w(uint32_t v){ fwrite(&v,4,1,out); }
typedef struct { uint32_t i; int n, r; } host_t;
static uint32_t calls; static uint64_t seed=1; static uint32_t r(uint32_t n){ seed=(seed*1103515245u+12345u)%2147483648u; return (uint32_t)(seed>>8)%n; }
static int stub(void* u,int32_t* st,int* sp){ host_t* h=u; uint32_t s=h->i*7919u+calls++; for(int k=0;k<h->n;k++) s=s*31u+(uint32_t)st[*sp-h->n+k]; *sp-=h->n;
  if(h->r) st[(*sp)++]=(int32_t)(s%5==0?0:s%1000); return 0; }
static const char* why(const char* m){ static const char* T[][2]={{"stack underflow","Underflow"},{"not enough args","Underflow"},{" needs ","Underflow"},{"stack overflow","Overflow"},
  {"instruction limit","Paused"},{"call depth","TooDeep"},{"global_get","BadGlobal"},{"global_set","BadGlobal"},{"get ","BadLocal"},{"set ","BadLocal"},{"tee ","BadLocal"},
  {"by zero","ByZero"},{"integer overflow","TooLarge"},{"out of memory","OutOfMemory"},{"OOB","OutOfBounds"},{"nested deeper","TooNested"},{"stray else","StrayElse"},
  {"out of range","BadLabel"},{"unknown opcode","Unknown"},{"truncated","Truncated"},{"bad func","BadFunction"},{"bad host","BadFunction"},{"declared returns","NoResult"},{"malformed","Malformed"}};
  for(size_t i=0;i<sizeof T/sizeof*T;i++) if(strstr(m,T[i][0])) return T[i][1]; return m; }
static uint32_t sum(const uint8_t* b,size_t from,size_t n){ uint32_t s=0; for(size_t i=0;i<n;i++) if(i%8==0&&i+8<=n&&*(const uint64_t*)(b+i)==0) i+=7; else if(b[i]) s+=((uint32_t)(from+i)*2654435761u+1u)*b[i]; return s; }
int main(int c,char** v){ if(c<2) return 1; out=fopen(v[1],"wb"); static char path[4096]; int mods=0,bad=0,every=c>2?atoi(v[2]):1,broken=c>3?atoi(v[3]):0; w(every);
 while(fgets(path,sizeof path,stdin)){ path[strcspn(path,"\n")]=0; FILE* f=fopen(path,"rb"); if(!f) return 2; fseek(f,0,SEEK_END); long n=ftell(f); rewind(f); char* t=calloc(n+1,1); fread(t,1,n,f); fclose(f);
  nb_module* m=nb_parse(t,path); if(!m||nb_module_error_count(m)){ bad++; continue; } nb_bytecode* bc=nb_emit_bytecode(m,1); if(!bc){ bad++; continue; }
  int nx=nb_bytecode_extern_count(bc); nb_host_binding* hb=calloc(nx+1,sizeof*hb); host_t* hs=calloc(nx+1,sizeof*hs);
  for(int i=0;i<nx;i++){ const nb_extern* e=nb_bytecode_extern(bc,i); hs[i]=(host_t){(uint32_t)i,e->n_params,e->ret!=NB_T_NONE}; hb[i].name=e->name; hb[i].n_params=e->n_params; hb[i].returns=e->ret!=NB_T_NONE; hb[i].fn=stub; hb[i].user=&hs[i]; }
  int pages=nb_module_meta(m)->memory; nb_program* p=nb_program_link(bc,hb,nx); if(!p){ bad++; continue; } nb_program_set_initial_pages(p,pages);
  w(1); w((uint32_t)(p->mem_max/65536)); w(p->n_globals); for(int i=0;i<p->n_globals;i++) w((uint32_t)p->globals[i]);
  w(p->n_data); for(int i=0;i<p->n_data;i++){ w(p->data_off[i]); w(p->data_len[i]); fwrite(p->data_bytes[i],1,p->data_len[i],out); }
  w(nx); for(int i=0;i<nx;i++){ w(hs[i].n); w(hs[i].r); }
  int nf=nb_bytecode_func_count(bc); w(nf); unsigned char** code=calloc(nf+1,sizeof*code); for(int i=0;i<nf;i++){ pfunc* q=&p->funcs[i]; code[i]=malloc(q->bytecode_len+1); for(size_t j=0;j<q->bytecode_len;j++) if((int)r(1000)<broken) q->bytecode[j]=r(4)?(unsigned char)r(82):r(2)?0:255; memcpy(code[i],q->bytecode,q->bytecode_len); } for(int i=0;i<nf;i++){ pfunc* q=&p->funcs[i]; w(q->param_count); w(q->local_count); w(q->returns); w((uint32_t)q->bytecode_len); fwrite(q->bytecode,1,q->bytecode_len,out); }
  for(int i=0;i<nf;i+=every) for(int k=0;k<3;k++){ nb_program_free(p); p=nb_program_link(bc,hb,nx); nb_program_set_initial_pages(p,pages); calls=0; if(broken) for(int j=0;j<nf;j++) memcpy(p->funcs[j].bytecode,code[j],p->funcs[j].bytecode_len);
   int32_t a[64]; int na=p->funcs[i].param_count; if(na>64) return 3; for(int j=0;j<na;j++) a[j]= k==0?0 : k==1?j+1 : (int32_t)(4096*(j+1)+j*7-(j==2?70000:0));
   nb_interp_opts o; memset(&o,0,sizeof o); o.instructions_max=STEPS; nb_interp_result r=nb_interp_call_at(p,i,a,na,&o);
   uint32_t s=sum(p->memory,0,p->lo_used); if(p->hi_end>p->hi_lo&&p->hi_used>p->hi_lo) s+=sum(p->hi_mem,p->hi_lo,p->hi_used-p->hi_lo);
   uint32_t g=0; for(int j=0;j<p->n_globals;j++) g=g*31u+(uint32_t)p->globals[j];
   printf("%d %d %d %s %u %d %u %u %zu\n",mods,i,k,r.trapped?why(o.trap_msg):"Done",r.trapped?0:r.returns?(uint32_t)r.value:0,r.insn_count,s,g,p->mem_max/65536); }
  mods++; nb_program_free(p); nb_bytecode_free(bc); nb_free(m); free(t); free(hb); free(hs); }
 w(0); fclose(out); fprintf(stderr,"%d modules, %d not loaded\n",mods,bad); }
