/* What the parts of the glue share: the kernel's tables and pools, the modules that the image carries, and the native services.
 * None of this is proven. The proven crates are behind kernel.h, as arm/mir2c.py translated them. */
#ifndef SCREEN_GLUE_H
#define SCREEN_GLUE_H
#include <stddef.h>
#include <stdint.h>
#include "kernel.h"
#include "base.h"

/* How much of everything there is. A module set that needs more is refused at load, with the name of what ran out. */
#ifndef MODS
#define MODS 384
#endif
#define CODE (20u << 20)          /* bytes of built modules, all together */
#define FUNCS 65536               /* functions of modules */
#define HOSTS 32768               /* names that modules ask for, each module's own list */
#define SITES 1048576              /* calls in the modules' code */
#define PIECES 65536              /* pieces of data to put into memory at load */
#define EXTERNS 32768             /* extern lines */
#define GLOBALS 65536
#define OFFERS 16384              /* functions that can be called by name: modules' exports and native services */
#define KINDS 131072
#define NAMES 131072
#define TEXTS (4u << 20)            /* bytes of all names together, each once */
#define MAPS 4718592              /* granules of address space, all modules together: 18 GB. A module with mem_grow has all of memory::MOST */
#define FRAMES 65536              /* granules of memory that can be held: 256 MB */
#define SERVICES 4096
#define STACK 16384
#define CALLS 1024
#define LOCALS 65536
#define ACTS 40
#define PATH 32

#define REF(T, p, n) ((core_slice_RefSlice_of_##T){(uint8_t*)(p), (uint64_t)(n)})
#define MUT(T, p, n) ((core_slice_MutSlice_of_##T){(uint8_t*)(p), (uint64_t)(n)})

/* A module that the image carries: its .nb text as it is in NEos, and the NBW1 bytes that NEos's own parser and bytecode maker
 * made of that text on the computer that built the image. */
struct carried { const char* path; const uint8_t* text; const uint8_t* text_end; const uint8_t* built; const uint8_t* built_end; };
extern const struct carried carried[];
extern const uint64_t carried_count;
extern const uint8_t script[], script_end[];

struct module {
    const char* name;             /* from its header, `// name:` */
    size_t name_len;
    const uint8_t* text;
    size_t text_len;
    size_t footer;                /* where its last `// cas10:` line is in the text, or text_len */
    built_Built built;
    size_t externs_at, bfuncs_at, sites_at, pieces_at;
    uint32_t name_id;
    uint64_t born_ms;
    char file[13];                /* its file in the card's folder MODULES. Empty: none yet */
    size_t file_foot, file_len;   /* in that file, as it is now: where the footer begins, and where it ends */
    uint8_t footer_dirty, text_dirty, is_temp;   /* to be saved: values of its footer, more than those. Never to be saved */
    const char* unsaved;          /* why the last save failed. Its changes are in memory only then */
};
struct refused { const char* path; const char* name; size_t name_len; const char* why; };
extern struct refused refused[MODS];
extern size_t refused_n;

/* A function of the native module. `level`: nothing uses it any more, services.c only passes it on. */
struct call { int level; size_t caller; const uint32_t* args; size_t n; };
typedef int32_t (*service_fn)(const struct call* call, int op);
enum { REAL, STUB_HOST, STUB_ABSENT };
struct service { const char* name; size_t name_len; service_fn fn; int op; int kind; uint64_t calls; uint8_t returns; uint8_t params; int32_t answer; };

extern struct module mods[MODS];
extern size_t mods_n;
extern struct service services[SERVICES];
extern size_t services_n;

/* load.c */
void load_all(void);
uint32_t name_id(const uint8_t* text, size_t len, int make);          /* 0: not known, and not made */
const char* name_text(uint32_t id, size_t* len);
long function_named(uint32_t id);                                     /* its place in the table of functions, or -1 */
long module_named(const char* name, size_t len);
void say_function(size_t who, size_t func);                           /* the name of a module's function, by its number */
long init_function(size_t who);                                       /* the function NEos would call to start it, or -1 */
void set_text(struct module* m, const uint8_t* text, size_t len);
void load_file(const char* path, const uint8_t* text, size_t len);
void card_load(void);                                                 /* card.c: every module of the card's folder MODULES */
#define CARD_PATH 64
int card_entry(const char* dir, uint32_t at, const char** name, uint32_t* size, int* is_dir);   /* entry `at` of a folder of the card; 0: none */
int card_put_sectors(uint32_t lba, uint32_t n, const uint8_t* from);                            /* 1: written */
void card_changed(void);                                                                        /* something was written: read anew */
long card_read(const char* dir, const char* name, uint32_t offset, uint8_t* to, uint32_t n);    /* how many bytes came, or -1 */
int card_sectors(uint32_t lba, uint32_t n, uint8_t* to);                                        /* 1: read */
int32_t card_stat(uint32_t what);
long parse_text(const char* name, const char* text, size_t len, const uint8_t** built);   /* source.c: its bytes, until the next one */
int place_lines(size_t who);                                          /* NEos's `// place:` lines: 0, or -1 and it must not run */
void place_data(size_t who);                                          /* puts its pieces of data into its memory */
extern gate_Function functions[OFFERS];
extern uint64_t name_first[NAMES + 1], name_next[OFFERS];   /* the functions of one name, chained by gate::index: the gate goes over those alone */
extern route_Shape shapes[OFFERS];
extern uint64_t numbers[OFFERS];
extern whole_Program progs[MODS];
/* Modules that come and go while the system runs. */
int is_loaded(size_t who);
void came_from(size_t who, const char* file);
long load_text(const uint8_t* text, size_t len, const char* name, size_t name_len, const uint8_t* built, size_t built_len);  /* its slot, or -1 */
extern const char* text_error;                                        /* why load_text refused */
int unload(size_t who);                                               /* 0: it can't go now */
void say_pools(void);

/* run.c */
enum { RAN_DONE, RAN_TRAPPED, RAN_STOPPED, RAN_BUSY, RAN_BAD, RAN_FULL, RAN_BUDGET };
struct ran { int how; int detail; int has_value; uint32_t value; };
/* What a number of a call stands for, if `len` is not 0: `from` is put into the module's bridge, and its address there takes the
 * place of the number. If `back` is not NULL, what the function left there is copied to it afterwards. */
struct give { const void* from; void* back; size_t len; };
/* Under a native function: in whose name the call is routed, counted and clamped. The kernel's own, or the module's that called
 * the native function. When nothing runs, the function is simply the first. */
enum in_name { AS_KERNEL, AS_CALLER };
/* Runs a function, by its place in the table of functions, to its end. */
struct ran run_function(enum in_name as, long f, const uint32_t* args, size_t n, const struct give* gives);
/* The same, with as many steps as it takes: they don't count against the call that is under way. */
int run_has_module(size_t who);             /* whether one of that module's functions is under way */
extern uint64_t acts_n;                    /* how many functions are under way, one inside the other: 0 between two calls */
struct ran run_unlimited(long f, const uint32_t* args, size_t n, const struct give* gives);
/* A module's state in the registry. One that waits is woken by the first call to it: its init runs, and then the call. */
enum { WAITS = 1, READY = 2 };
const char* trap_name(int trap);
const char* refusal_name(int refusal);
extern uint64_t steps_taken, turns_taken, service_calls, woken_n;
void native_forget(size_t who);          /* (with -DNATIVE) a module's slot gets another module: its machine code counts no more */
extern uint64_t nat_modules, nat_refused, nat_runs;
extern uint32_t native_epoch;             /* counts the changes of the module set */

/* A module's memory, for the services. */
uint64_t mem_size(size_t who);
int mem_get(size_t who, uint32_t addr, uint8_t* to, size_t n);         /* 0: all inside its addresses */
size_t mem_text(size_t who, uint32_t addr, char* to, size_t max);      /* up to its 0; the length */
int mem_put(size_t who, uint32_t addr, const uint8_t* from, size_t n); /* 0: written */

/* save.c */
#define CARD_DIR "MODULES"
int save_pending(void);
int save_changed(size_t most);             /* changed modules into their files, at most so many: how many were written */
int saves_waiting(void);                   /* how many could not be written */
int saves_retry(void);
int card_append(const char* dir, const char* name, const uint8_t* from, size_t n);   /* 1: done */
int card_delete(const char* dir, const char* name);

/* services.c */
service_fn service_find(const uint8_t* name, size_t len, int* op);
int32_t stub_answer(const uint8_t* name, size_t len);                 /* what a stub of this name answers: 0, but for a few */
const char* ran_text(const struct ran* ran);
void services_start(void);
void services_report(void);
extern size_t drawing_for;        /* the module whose memory the drawing calls read */

/* files.c: a module's footer and data blocks, read from its text. Changes are kept in memory, and never saved. */
int footer_get(const struct module* m, const char* key, char* to, size_t max);          /* its length, or -1 */
void footer_set(const struct module* m, const char* key, const char* value);
void footer_default(const struct module* m, const char* key, const char* value);
int footer_count(const struct module* m);
int footer_item(const struct module* m, int index, char* key, char* value, size_t max);
long block_size(const struct module* m, const char* name);                              /* -1: no such block */
long block_read(const struct module* m, const char* name, size_t offset, uint8_t* to, size_t n);
int block_write(const struct module* m, const char* name, const uint8_t* from, size_t n);
int footer_set_at(const struct module* m, size_t i, const char** key, size_t* key_len, const char** value, size_t* value_len);
int footer_was_set(const struct module* m, const char* key, size_t len, size_t* which, const char** value, size_t* value_len);
int block_at_place(const struct module* m, size_t i, const char** name, size_t* name_len, const uint8_t** at, size_t* n);
const uint8_t* block_written(const struct module* m, const char* name, size_t len, size_t* which, size_t* n);
int header_get(const struct module* m, const char* key, char* to, size_t max);
footer_Grant footer_grant(const struct module* m);                                      /* the hardware that its footer gives it */
void files_forget(const struct module* m);                                              /* the module is taken out */
extern uint32_t dirty_seq;

/* usb.c */
void usb_forget(size_t who);                                                            /* the module is taken out */

/* source.c: a program's text is compiled and loaded while the system runs, as in NEos's shell. */
service_fn source_service(const uint8_t* name, size_t len, int* op);
void shared_default(const char* key, const char* value);          /* a default that some module was given: a program gets it too */
extern char same_name[96];                                          /* the last text had two functions of one name: which */
void tell_left_out(void);
void source_forget(const uint8_t* text);                          /* the text's memory is free again */
#endif
