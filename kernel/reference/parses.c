/* NEos's own parser and bytecode maker (nb_parse, nb_emit_bytecode, nb_bytecode_write), unchanged, on NB text. For each file named on
   standard input it takes the text as it is, and then damaged copies of it: cut short, with bytes changed, with lines taken out,
   doubled or swapped, and with words put in that are likely to matter. It writes every case to `OUT`, and prints what NEos makes of
   each: `no`, or the length of the built module and a sum of its bytes. parses.rt builds the same cases with `parse/`, and the two
   have to print the same.
   OUT HURT SEED [CASE FILE]: HURT damaged copies of each kind for each text of at most 256 KB (a tenth of that up to 2 MB, none above),
   chosen from SEED. With CASE and FILE, the built bytes of that one case are also written to FILE. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nb_parse.h"
#include "nb_emit_bytecode.h"
static FILE* out; static void w(uint32_t v){ fwrite(&v,4,1,out); }
static uint64_t seed=1; static uint32_t r(uint32_t n){ seed=(seed*1103515245u+12345u)%2147483648u; return n?(uint32_t)(seed>>8)%n:0; }
static uint32_t sum(const void* p,size_t n){ const unsigned char* b=p; uint32_t s=2166136261u; for(size_t i=0;i<n;i++) s=(s^b[i])*16777619u; return s; }
static long cases,built,twos,want=-1; static const char* want_file;
static void one(const char* b,size_t n){ w((uint32_t)n); fwrite(b,1,n,out);
  char* t=calloc(n+1,1); memcpy(t,b,n); nb_module* m=nb_parse(t,"case"); nb_bytecode* bc=NULL; unsigned char* o=NULL; size_t len=0;
  /* NEos's checker calls two functions of one name an error (nb_validate.c, check_module, 2026-12-28); its parser does not. */
  int two=0; if(m) for(int i=0,nf=nb_module_func_count(m);i<nf&&!two;i++) for(int j=i+1;j<nf&&!two;j++){
    const char *x=nb_module_func(m,i)->name,*y=nb_module_func(m,j)->name; two=x&&y&&!strcmp(x,y); }
  twos+=two&&nb_module_error_count(m)==0;
  if(m&&nb_module_error_count(m)==0&&!two) bc=nb_emit_bytecode(m,1);
  if(bc) o=nb_bytecode_write(bc,&len);
  if(o){ built++; printf("%ld %zu ok %zu %u\n",cases,n,len,sum(o,len)); if(cases==want){ FILE* f=fopen(want_file,"wb"); fwrite(o,1,len,f); fclose(f); } }
  else if(m&&nb_module_error_count(m)) printf("%ld %zu no\n",cases,n);
  else printf("%ld %zu no\n",cases,n);
  /* NEos's nb_free frees the same memory twice when a struct has two `field` lines or more (nb_parse.c keeps each realloc'd
     list of a struct's fields to free later, the ones realloc already freed too). A text that may do that is not freed here. */
  int fields=0; for(const char* f=t;(f=strstr(f,"field"));f+=5) fields++;
  cases++; free(o); if(bc) nb_bytecode_free(bc); if(m&&fields<2) nb_free(m); free(t); }
static const char* const WORDS[]={"0","-1","0x","0x10","08","017","1e","1e5","1.5",".","-","+","0xFFFFFFFFF","99999999999999999999","1e40","1e-50","0x1p3",
  "func","export","param","local","const","global","struct","field","string","end","if","else","block","loop","push","pushf","get","set","tee",
  "global_get","global_set","call","load","store","load8","store16","fload","fstore","branch","jump","return","select","nop","rem_u","memoff","band",
  "->","i32","i64","f32","f64","void","x","\"","//","// memory: 3","// extern i32 f(str, buf, out, i32)","// init: go","// format: nb","// decoder:","\n","\r","\t",":","(",")",","};
#define NW (sizeof WORDS/sizeof WORDS[0])
/* where line `k` of the text begins, and where the text ends if it has fewer */
static size_t line_at(const char* b,size_t n,uint32_t k){ size_t at=0; while(k&&at<n){ const char* e=memchr(b+at,'\n',n-at); if(!e) return n; at=(size_t)(e-b)+1; k--; } return at; }
static uint32_t lines_of(const char* b,size_t n){ uint32_t c=1; for(size_t i=0;i<n;i++) if(b[i]=='\n') c++; return c; }
int main(int c,char** v){ if(c<2) return 1; out=fopen(v[1],"wb"); static char path[4096]; int texts=0,hurt=c>2?atoi(v[2]):4; if(c>3) seed=(uint64_t)atoi(v[3]);
 if(c>5){ want=atol(v[4]); want_file=v[5]; }
 while(fgets(path,sizeof path,stdin)){ path[strcspn(path,"\n")]=0; FILE* f=fopen(path,"rb"); if(!f) return 2; fseek(f,0,SEEK_END); long nl=ftell(f); rewind(f);
  size_t n=(size_t)nl; char* b=malloc(n+1); if(fread(b,1,n,f)!=n) return 2; fclose(f); char* d=malloc(2*n+4096);
  one(b,n); texts++;
  int h=n<=(256u<<10)?hurt:n<=(2u<<20)?hurt/10:0; uint32_t nlines=lines_of(b,n);
  for(int k=0;k<h&&n>4;k++){
   /* cut short: anywhere, and at the end of a line */
   one(b,r((uint32_t)n)); one(b,line_at(b,n,r(nlines)));
   /* 1 to 4 bytes changed: to any byte, and to one that is likely to matter */
   memcpy(d,b,n); { int nb=1+(int)r(4); for(int j=0;j<nb;j++) d[r((uint32_t)n)]=(char)r(256); } one(d,n);
   memcpy(d,b,n); { int nb=1+(int)r(4); for(int j=0;j<nb;j++) d[r((uint32_t)n)]="\n \t\"/:(),-+0x9e.\r_#ag"[r(21)]; } one(d,n);
   /* a line taken out, a line doubled, two lines swapped */
   { uint32_t l=r(nlines); size_t a=line_at(b,n,l),e=line_at(b,n,l+1); memcpy(d,b,a); memcpy(d+a,b+e,n-e); one(d,n-(e-a));
     memcpy(d,b,e); memcpy(d+e,b+a,e-a); memcpy(d+e+(e-a),b+e,n-e); one(d,n+(e-a));
     uint32_t l2=r(nlines); size_t a2=line_at(b,n,l2),e2=line_at(b,n,l2+1);
     if(e<=a2){ size_t at=0; memcpy(d,b,a); at=a; memcpy(d+at,b+a2,e2-a2); at+=e2-a2; memcpy(d+at,b+e,a2-e); at+=a2-e; memcpy(d+at,b+a,e-a); at+=e-a; memcpy(d+at,b+e2,n-e2); one(d,n); } }
   /* a word put in the place of another, or before it */
   { size_t at=r((uint32_t)n); while(at<n&&b[at]!=' '&&b[at]!='\n') at++; while(at<n&&(b[at]==' '||b[at]=='\n')) at++;
     size_t e=at; if(r(2)) while(e<n&&b[e]!=' '&&b[e]!='\n'&&b[e]!='\r') e++;
     const char* wd=WORDS[r(NW)]; size_t wl=strlen(wd); memcpy(d,b,at); memcpy(d+at,wd,wl); size_t to=at+wl; if(e==at) d[to++]=' '; memcpy(d+to,b+e,n-e); one(d,to+(n-e)); }
  }
  free(d); free(b); }
 fclose(out); fprintf(stderr,"%d texts, %ld cases, %ld built by NEos, %ld with two functions of one name\n",texts,cases,built,twos); return 0; }
