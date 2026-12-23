/* NEos's own reader of built modules (nb_bytecode_read), on NEos's own modules. For each .nb file named on standard input it makes the
   bytes with NEos's writer (nb_bytecode_write), and then damaged copies of them: cut short, with bytes changed at random, with a byte or
   a number changed to one that is likely to matter, and with bytes added. It writes every case to `OUT`, and prints what its reader
   says of each. built.rt reads `OUT` with the proven reader, and the two have to print the same: whether it is a module, and all that
   is in it.
   OUT HURT SEED: HURT damaged copies of each kind for each module, chosen from SEED. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nb_parse.h"
#include "nb_emit_bytecode.h"
static FILE* out; static void w(uint32_t v){ fwrite(&v,4,1,out); }
static uint64_t seed=1; static uint32_t r(uint32_t n){ seed=(seed*1103515245u+12345u)%2147483648u; return (uint32_t)(seed>>8)%n; }
static uint32_t sum(const void* p,size_t n){ const unsigned char* b=p; uint32_t s=2166136261u; for(size_t i=0;i<n;i++) s=(s^b[i])*16777619u; return s; }
static void text(const char* s){ if(!s) printf(" -"); else printf(" %zu:%u",strlen(s),sum(s,strlen(s))); }
static long cases,read_ok;
static void one(const unsigned char* b,size_t n){ w((uint32_t)n); fwrite(b,1,n,out);
  unsigned char* own=malloc(n?n:1); memcpy(own,b,n); nb_bytecode* bc=nb_bytecode_read(own,n);
  if(!bc){ printf("%ld %zu no\n",cases++,n); free(own); return; } read_ok++;
  const nb_bc_meta* m=nb_bytecode_meta(bc); int nx=nb_bytecode_extern_count(bc),nf=nb_bytecode_func_count(bc),ng=nb_bytecode_global_count(bc),nd=nb_bytecode_data_count(bc),ns=0;
  for(int i=0;i<nf;i++) ns+=nb_bytecode_func(bc,i)->n_call_sites;
  printf("%ld %zu module",cases++,n); text(m->format); text(m->decoder); text(m->init); printf(" %d %d %d %d %d %d\n",m->memory,nx,nf,ns,ng,nd);
  for(int i=0;i<nx;i++){ const nb_extern* e=nb_bytecode_extern(bc,i); printf("x"); text(e->name); printf(" %u %d %u %u %u %u\n",(unsigned)e->ret,e->n_params,e->str_mask,e->buf_mask,e->out_mask,(unsigned)e->line); }
  for(int i=0;i<nf;i++){ const nb_emitted_func* f=nb_bytecode_func(bc,i); uint32_t t=2166136261u;
    for(int j=0;j<f->param_count;j++) t=(t^(uint32_t)f->param_types[j])*16777619u; for(int j=0;j<f->local_count;j++) t=(t^(uint32_t)f->local_types[j])*16777619u;
    printf("f"); text(f->name); printf(" %d %d %d %d %u %u %zu:%u %d\n",f->exported,f->param_count,f->local_count,f->returns,(unsigned)f->return_type,t,f->bytecode_len,sum(f->bytecode,f->bytecode_len),f->n_call_sites);
    for(int j=0;j<f->n_call_sites;j++){ printf("s %d",f->call_offsets[j]); text(f->call_targets[j]); printf("\n"); } }
  for(int i=0;i<ng;i++) printf("g %u\n",(uint32_t)nb_bytecode_global_init(bc,i));
  for(int i=0;i<nd;i++){ uint32_t o; const unsigned char* p; int l; nb_bytecode_data(bc,i,&o,&p,&l); printf("d %u %d:%u\n",o,l,sum(p,(size_t)l)); }
  nb_bytecode_free(bc); free(own); }
static void put(unsigned char* c,size_t at,uint32_t v){ c[at]=(unsigned char)v; c[at+1]=(unsigned char)(v>>8); c[at+2]=(unsigned char)(v>>16); c[at+3]=(unsigned char)(v>>24); }
int main(int c,char** v){ if(c<2) return 1; out=fopen(v[1],"wb"); static char path[4096]; int mods=0,bad=0,hurt=c>2?atoi(v[2]):20; if(c>3) seed=(uint64_t)atoi(v[3]);
 while(fgets(path,sizeof path,stdin)){ path[strcspn(path,"\n")]=0; FILE* f=fopen(path,"rb"); if(!f) return 2; fseek(f,0,SEEK_END); long n=ftell(f); rewind(f); char* t=calloc(n+1,1); if(fread(t,1,n,f)!=(size_t)n) return 2; fclose(f);
  nb_module* m=nb_parse(t,path); if(!m||nb_module_error_count(m)){ bad++; continue; } nb_bytecode* bc=nb_emit_bytecode(m,1); if(!bc){ bad++; continue; }
  size_t len=0; unsigned char* b=nb_bytecode_write(bc,&len); if(!b) return 3; unsigned char* d=malloc(len+8);
  one(b,len);
  for(int k=0;k<hurt;k++){
   /* cut short: anywhere, and near the start */
   one(b,r((uint32_t)len)); one(b,r(len<200?(uint32_t)len:200));
   /* 1 to 4 bytes changed: anywhere, in the first 200, and in the last 200 */
   for(int where=0;where<3;where++){ memcpy(d,b,len); int nb=1+(int)r(4); for(int j=0;j<nb;j++){ size_t span=where&&len>200?200:len; size_t at=r((uint32_t)span); if(where==2) at=len-1-at; d[at]=(unsigned char)r(256); } one(d,len); }
   /* a byte changed to a small number, as a type or a count might be: twice */
   for(int twice=0;twice<2;twice++){ memcpy(d,b,len); d[r((uint32_t)len)]=(unsigned char)r(9); one(d,len); }
   /* a number changed: to one near it, to a large one, to "no text" */
   memcpy(d,b,len); { size_t at=r((uint32_t)(len-3)); if(r(2)) at=r(len<203?(uint32_t)(len-3):200); uint32_t old=(uint32_t)d[at]|((uint32_t)d[at+1]<<8)|((uint32_t)d[at+2]<<16)|((uint32_t)d[at+3]<<24);
     uint32_t kind=r(6); put(d,at,kind==0?old+1:kind==1?old-1:kind==2?0xFFFFFFFFu:kind==3?0x7FFFFFFFu+r(3):kind==4?r(40):(uint32_t)len-r(64)); } one(d,len);
   /* bytes added at the end, and the end mark moved */
   memcpy(d,b,len); { size_t more=1+r(8); for(size_t j=0;j<more;j++) d[len+j]=(unsigned char)r(256); one(d,len+more); if(len>=4){ memmove(d+len-4+more,b+len-4,4); one(d,len+more); } }
  }
  mods++; free(d); free(b); nb_bytecode_free(bc); nb_free(m); free(t); }
 fclose(out); fprintf(stderr,"%d modules built, %d not, %ld cases, %ld read by NEos\n",mods,bad,cases,read_ok); return 0; }
