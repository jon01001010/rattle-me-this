/* What the parts of the glue share: the kernel's tables and pools, the modules that the image carries, and the native services.
 * None of this is proven. The proven crates are behind kernel.h, as arm/mir2c.py translated them. */
#ifndef SCREEN_GLUE_H
#define SCREEN_GLUE_H
#include <stddef.h>
#include <stdint.h>
#include "kernel.h"
#include "base.h"

/* How much of everything there is. A module set that needs more is refused at load, with the name of what ran out. */
#define MODS 256
#define CODE (16u << 20)          /* bytes of built modules, all together */
#define FUNCS 65536               /* functions of modules */
#define HOSTS 32768               /* names that modules ask for, each module's own list */
#define SITES 1048576              /* calls in the modules' code */
#define PIECES 65536              /* pieces of data to put into memory at load */
#define EXTERNS 32768             /* extern lines */
#define GLOBALS 65536
#define OFFERS 16384              /* functions that can be called by name: modules' exports and native services */
#define KINDS 131072
#define NAMES 131072
#define MAPS 262144               /* granules of address space, all modules together: 1 GB */
#define FRAMES 32768              /* granules of memory that can be held: 128 MB */
#define SERVICES 4096
#define LEVELS 10                 /* a call by name from a native service (host_call) runs one level up; so does the start of a module that waited */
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
    /* How it starts, as NEos's shell decides it (load.c, main.c). */
    uint8_t first;                /* one of the modules that start before the others: its init runs before any other */
    uint8_t waits;                /* not started: its data is put in place and its init runs at the first call into it */
    uint8_t no_code;              /* it has no function that can be called: nothing of it ever runs */
    uint8_t woke;                 /* it waited, and a call woke it */
    int init_how;                 /* INIT_NONE, INIT_WAITS, or how its init ended (RAN_*) */
    int init_detail;
    uint64_t init_steps, init_ms;
    uint32_t woke_by;             /* the module whose call woke it */
    /* What the glue counts of it, for host_kstat and the table at the end. */
    uint64_t calls_in, calls_out, draws, faults, born_ms;
    uint32_t reach[MODS / 32], reach_n;
};
enum { INIT_NONE = -1, INIT_WAITS = -2 };
struct refused { const char* path; const char* name; size_t name_len; const char* why; };
extern struct refused refused[MODS];
extern size_t refused_n;
extern int park_mode;             /* 1: ramload's footer says `disk: 1`, so modules wait as NEos lets them wait */

/* A function of the native module. */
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
void place_data(size_t who);                                          /* puts its pieces of data into its memory */
void module_wake(size_t who, int level, size_t by);                   /* starts a module that waited (main.c) */
void count_call(size_t from, size_t to);
extern uint64_t code_n, funcs_n, hosts_n, offers_n, kinds_n, maps_n, globals_n, frames_held;
extern uint32_t service_by[SERVICES][MODS];                           /* how often each module called each native function */
extern gate_Function functions[OFFERS];
extern route_Shape shapes[OFFERS];
extern uint64_t numbers[OFFERS];
extern whole_Program progs[MODS];

/* run.c */
enum { RAN_DONE, RAN_TRAPPED, RAN_STOPPED, RAN_BUSY, RAN_BAD, RAN_TOO_DEEP, RAN_BUDGET };
struct ran { int how; int detail; int has_value; uint32_t value; };
/* Runs function `func` of module `who` to its end. A text in `texts[i]` is put into the module's bridge, and its address
 * takes the place of number `i`. */
struct ran run_function(int level, size_t who, size_t func, const uint32_t* args, size_t n, const char* const* texts);
const char* trap_name(int trap);
const char* refusal_name(int refusal);
extern uint64_t steps_taken, turns_taken, service_calls;

/* A module's memory, for the services. */
uint64_t mem_size(size_t who);
int mem_get(size_t who, uint32_t addr, uint8_t* to, size_t n);         /* 0: all inside its addresses */
size_t mem_text(size_t who, uint32_t addr, char* to, size_t max);      /* up to its 0; the length */
int mem_put(size_t who, uint32_t addr, const uint8_t* from, size_t n); /* 0: written */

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
int header_get(const struct module* m, const char* key, char* to, size_t max);
extern uint32_t dirty_seq;
#endif
