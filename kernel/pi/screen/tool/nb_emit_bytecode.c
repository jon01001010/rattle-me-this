/* nb_emit_bytecode.c — AST → JSON bytecode (nbasm.js-compatible). */

#include "nb_emit_bytecode.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ─── Opcode table (matches nbasm.js exactly) ────────────────────────── */

typedef struct { const char* name; unsigned char code; } op_def;
static const op_def OPS[] = {
    {"nop",0},  {"push",1}, {"pushf",2}, {"get",3}, {"set",4}, {"tee",5},
    {"drop",6}, {"dup",7},
    /* WASM globals (global.get / global.set). The 4-byte arg is the index
     * into the module's `global` declarations. */
    {"global_get",8}, {"global_set",9},
    {"add",10}, {"sub",11}, {"mul",12}, {"div",13}, {"mod",14},
    /* Unsigned variants are distinct WASM opcodes with different results
     * for values >= 2^31, so each gets its own bytecode. */
    {"div_u",15}, {"mod_u",16}, {"rem_u",16},
    {"eq",20},  {"ne",21},  {"lt",22},  {"gt",23},  {"le",24}, {"ge",25}, {"eqz",26},
    {"lt_u",27},{"gt_u",28},{"le_u",29},{"ge_u",36},
    {"and",30}, {"or",31},  {"xor",32}, {"shl",33}, {"shr",34}, {"shr_u",35},
    {"load",40},{"store",41},{"load8",42},{"store8",43},
    /* i32.load16_u / i32.store16 */
    {"load16",44},{"store16",45},
    /* 46 is internal: a memory-offset prefix emitted before a load/store
     * that carries a non-zero offset operand (WASM memarg). */
    {"if",50},  {"else",51},{"end",52}, {"block",53},{"loop",54},
    {"branch",55},{"jump",56},{"call",57},{"return",58},{"select",59},
    {"fadd",60},{"fsub",61},{"fmul",62},{"fdiv",63},{"fneg",64},
    {"i2f",65}, {"f2i",66}, {"fload",67},{"fstore",68},{"fabs",69},
    {"feq",70}, {"fne",71}, {"flt",72}, {"fgt",73}, {"fle",74}, {"fge",75},
    {"fsqrt",76},{"fmin",77},{"fmax",78},
    /* memory.size / memory.grow: pages of 64 KB. */
    {"mem_size",79},{"mem_grow",80},
    /* nb64: i64 (64-bit whole) values live as TWO i32 stack cells, low
     * then high (the halves convention; a 64-bit value crosses a module
     * call as two halves unchanged). An i64 constant is just `push lo`
     * then `push hi`. 81-119 reserved for i64; f64 (double) takes 120+. */
    {"lextend_s",81},{"lextend_u",82},{"lwrap",83},
    {"ladd",84},{"lsub",85},{"lmul",86},
    {"leqz",87},{"leq",88},{"llt_s",89},
    {"ldiv_s",90},{"ldiv_u",91},{"lrem_s",92},{"lrem_u",93},
    {"land",94},{"lor",95},{"lxor",96},
    {"lshl",97},{"lshr_s",98},{"lshr_u",99},{"lrotl",100},{"lrotr",101},
    {"lclz",102},{"lctz",103},{"lpopcnt",104},
    {"lne",105},{"lgt_s",106},{"lle_s",107},{"lge_s",108},
    {"llt_u",109},{"lgt_u",110},{"lle_u",111},{"lge_u",112},
    /* nb64: f64 (double) values are also two cells, the IEEE-754 bit
     * pattern low then high (120+). A double constant is `push lo_bits`
     * then `push hi_bits`. NaN results are the canonical 0x7FF8...0 to
     * match f64.nb. */
    {"dadd",120},{"dsub",121},{"dmul",122},{"ddiv",123},
    {"dneg",124},{"dabs",125},{"dsqrt",126},{"dmin",127},{"dmax",128},
    {"deq",129},{"dne",130},{"dlt",131},{"dgt",132},{"dle",133},{"dge",134},
    {"dfloor",135},{"dceil",136},{"dtrunc",137},{"dnearest",138},{"dcopysign",139},
    {"i2d_s",140},{"i2d_u",141},{"d2i_s",142},{"d2i_u",143},
    {"l2d_s",144},{"l2d_u",145},{"d2l_s",146},{"d2l_u",147},
    {"f2d",148},{"d2f",149},
    {NULL,0}
};

/* An opcode's name is looked up among those with its first letter: the
 * lists are made at the first call (the same whoever makes them). */
static int find_opcode(const char* name, unsigned char* out) {
    static unsigned char first[26], next[sizeof OPS / sizeof OPS[0]];   /* a place in OPS + 1 */
    static volatile int made;
    if (!made) {
        for (int i = (int)(sizeof OPS / sizeof OPS[0]) - 2; i >= 0; i--) {
            unsigned char* f = &first[OPS[i].name[0] - 'a'];
            if (*f != i + 1) { next[i] = *f; *f = (unsigned char)(i + 1); }
        }
        made = 1;
    }
    if (name[0] < 'a' || name[0] > 'z') return 0;
    for (int i = first[name[0] - 'a']; i; i = next[i - 1])
        if (!strcmp(OPS[i - 1].name, name)) { *out = OPS[i - 1].code; return 1; }
    return 0;
}

/* Opcodes that carry a 4-byte arg (matches nbasm.js list): push pushf get
 * set tee, branch jump call. */
static int op_has_arg(unsigned char op) {
    return (op >= 1 && op <= 5) || (op >= 55 && op <= 57);
}

/* ─── Local vector helper ─────────────────────────────────────────────── */

#ifndef VEC_INIT_CAP
#define VEC_INIT_CAP 8      /* a harness may set it: the list then grows sooner */
#endif
typedef struct { size_t len, cap, elem; } vec_hdr;
static void* vec_new(size_t e) {
    vec_hdr* h = calloc(1, sizeof(vec_hdr) + e * VEC_INIT_CAP);
    if (!h) return NULL;
    h->cap = VEC_INIT_CAP; h->elem = e;
    return (char*)(h + 1);
}
static vec_hdr* vh(void* v) { return ((vec_hdr*)v) - 1; }
static size_t vlen(void* v) { return v ? vh(v)->len : 0; }
static void* vpush(void* v, void* e) {
    if (!v) return NULL;
    vec_hdr* h = vh(v);
    if (h->len == h->cap) {
        size_t nc = h->cap * 2;
        vec_hdr* nh = realloc(h, sizeof(vec_hdr) + h->elem * nc);
        if (!nh) return NULL;
        nh->cap = nc; h = nh; v = (char*)(h + 1);
    }
    memcpy((char*)v + h->len * h->elem, e, h->elem);
    h->len++;
    return v;
}
static void vfree(void* v) { if (v) free(vh(v)); }

/* ─── Internal types ──────────────────────────────────────────────────── */

typedef struct {
    char*          name;        /* owned */
    int            param_count;
    int            local_count;
    int            returns;
    nb_type        return_type;
    nb_type*       param_types; /* owned */
    nb_type*       local_types; /* owned */
    unsigned char* bytecode;    /* owned */
    size_t         bytecode_len;
    int            n_call_sites;
    int*           call_offsets;
    char**         call_targets; /* owned strings */

    /* Cached struct for the public accessor */
    nb_emitted_func cache;
    /* Pointer arrays for cache.call_targets (since we expose const*const) */
    const char**   call_targets_view;
} efunc;

struct nb_bytecode {
    efunc*   funcs;      /* vec of efunc */
    int32_t* globals;    /* initial values of the module's globals */
    int      n_globals;
    /* Data segments (`string` declarations): offset + owned bytes. */
    uint32_t*       data_off;
    unsigned char** data_bytes;
    int*            data_len;
    int             n_data;
    /* What a loader asks besides the code: the header's words and the
     * extern lines (names owned; an extern's params are not kept). */
    nb_bc_meta      meta;
    char           *m_format, *m_decoder, *m_init;
    nb_extern*      externs;
    int             n_externs;
};

static char* dup_or_null(const char* s) { return s ? strdup(s) : NULL; }

static int resolve_global(const nb_module* m, const char* name) {
    int n = nb_module_global_count(m);
    for (int i = 0; i < n; i++) {
        const nb_global* g = nb_module_global(m, i);
        if (g && g->name && nb_is(g->name, name)) return i;
    }
    return -1;
}

/* ─── Emission ────────────────────────────────────────────────────────── */

static void emit_byte(unsigned char** buf, size_t* len, size_t* cap,
                      unsigned char b) {
    if (*len == *cap) {
        size_t nc = *cap ? *cap * 2 : 64;
        unsigned char* nb = realloc(*buf, nc);
        if (!nb) return;
        *buf = nb; *cap = nc;
    }
    (*buf)[(*len)++] = b;
}
static void emit_u32_le(unsigned char** buf, size_t* len, size_t* cap,
                        int32_t v) {
    uint32_t u = (uint32_t)v;
    emit_byte(buf, len, cap, (unsigned char)(u & 0xFF));
    emit_byte(buf, len, cap, (unsigned char)((u >> 8) & 0xFF));
    emit_byte(buf, len, cap, (unsigned char)((u >> 16) & 0xFF));
    emit_byte(buf, len, cap, (unsigned char)((u >> 24) & 0xFF));
}

/* Resolve a `get`/`set`/`tee` operand to a local index.
 * nbasm.js searches [...params, ...locals] in that order.
 * A function with many names (a translated C program's one large
 * function has thousands): a table of the function being made, the
 * first of a name as the lists read; no memory: the lists. */
#define VX_MIN 24
typedef struct { const char* name; int index; } vx_slot;
static vx_slot* g_vx;
static unsigned g_vx_cap;
static const nb_func* g_vx_func;

static unsigned vx_hash(const char* name) {
    unsigned h = 2166136261u;
    for (const unsigned char* c = (const unsigned char*)name; *c; c++) h = (h ^ *c) * 16777619u;
    return h;
}
static void vx_put(const char* name, int index) {
    if (!name) return;
    unsigned i = vx_hash(name) & (g_vx_cap - 1);
    for (; g_vx[i].name; i = (i + 1) & (g_vx_cap - 1))
        if (nb_is(g_vx[i].name, name)) return;
    g_vx[i].name = name; g_vx[i].index = index;
}
static int vx_make(const nb_func* f) {
    unsigned n = (unsigned)(f->n_params + f->n_locals), cap = 64;
    while (cap < n * 2) cap *= 2;
    if (cap > g_vx_cap) {
        vx_slot* t = realloc(g_vx, cap * sizeof *t);
        if (!t) { g_vx_func = NULL; return -1; }
        g_vx = t; g_vx_cap = cap;
    }
    memset(g_vx, 0, g_vx_cap * sizeof *g_vx);
    for (int i = 0; i < f->n_params; i++) vx_put(f->params[i].name, i);
    for (int i = 0; i < f->n_locals; i++) vx_put(f->locals[i].name, f->n_params + i);
    g_vx_func = f;
    return 0;
}
static void vx_drop(void) { free(g_vx); g_vx = NULL; g_vx_cap = 0; g_vx_func = NULL; }

static int resolve_var(const nb_func* f, const char* name) {
    if (f->n_params + f->n_locals > VX_MIN && (g_vx_func == f || vx_make(f) == 0)) {
        for (unsigned i = vx_hash(name) & (g_vx_cap - 1); g_vx[i].name; i = (i + 1) & (g_vx_cap - 1))
            if (nb_is(g_vx[i].name, name)) return g_vx[i].index;
        return -1;
    }
    for (int i = 0; i < f->n_params; i++)
        if (nb_is(f->params[i].name, name)) return i;
    for (int i = 0; i < f->n_locals; i++)
        if (nb_is(f->locals[i].name, name)) return f->n_params + i;
    return -1;
}

static int resolve_const(const nb_module* m, const char* name, int32_t* out) {
    int n = nb_module_const_count(m);
    for (int i = 0; i < n; i++) {
        const nb_const* c = nb_module_const(m, i);
        if (c && c->name && nb_is(c->name, name)) {
            *out = c->value;
            return 1;
        }
    }
    return 0;
}

/* The call sites found so far, let go when a function cannot be made. */
static void drop_sites(int* offs, char** tgts) {
    int n = (int)vlen(tgts);
    for (int i = 0; i < n; i++) free(tgts[i]);
    vfree(offs);
    vfree(tgts);
}

static int emit_function(const nb_module* m, const nb_func* f, efunc* ef,
                         int strict) {
    /* Header */
    ef->name = strdup(f->name);
    ef->param_count = f->n_params;
    ef->local_count = f->n_locals;
    ef->returns = (f->ret != NB_T_NONE);
    ef->return_type = f->ret;
    if (f->n_params > 0) {
        ef->param_types = malloc(sizeof(nb_type) * f->n_params);
        if (!ef->param_types) return -1;
        for (int i = 0; i < f->n_params; i++)
            ef->param_types[i] = f->params[i].type;
    }
    if (f->n_locals > 0) {
        ef->local_types = malloc(sizeof(nb_type) * f->n_locals);
        if (!ef->local_types) return -1;
        for (int i = 0; i < f->n_locals; i++)
            ef->local_types[i] = f->locals[i].type;
    }

    /* Body */
    unsigned char* bc = NULL;
    size_t bc_len = 0, bc_cap = 0;
    int* call_offs = vec_new(sizeof(int));
    char** call_tgts = vec_new(sizeof(char*));

    for (int i = 0; i < f->n_insns; i++) {
        const nb_insn* in = &f->insns[i];
        unsigned char op;
        if (!find_opcode(in->mnemonic, &op)) {
            if (strict) {
                free(bc); drop_sites(call_offs, call_tgts);
                return -1;
            }
            /* Permissive: skip unknown opcode but ALWAYS warn so a typo
             * like "band" (real opcode is "and") doesn't silently
             * miscompile. The validator doesn't catch this; this is the
             * last gate. Module-name shows where; line shows which line. */
            const char* modname = nb_module_filename(m);
            fprintf(stderr,
                    "nb: WARNING: unknown opcode '%s' in %s::%s line=%d "
                    "— silently dropped (typo? the bytecode WILL be wrong)\n",
                    in->mnemonic ? in->mnemonic : "(null)",
                    modname ? modname : "<m>",
                    f->name ? f->name : "<f>",
                    in->line);
            continue;
        }
        /* global_get/global_set name a module global. Some sources use
         * them as a synonym for get/set on a local; honour that when no
         * global of that name exists. */
        if (op == 8 || op == 9) {
            const char* nm = (in->okind == NB_OPR_NAME) ? in->arg.nm.name : NULL;
            int gi = nm ? resolve_global(m, nm) : -1;
            if (gi < 0) {
                int li = nm ? resolve_var(f, nm) : -1;
                if (li < 0) {
                    fprintf(stderr, "nb: %s::%s line=%d: unknown global '%s'\n",
                            nb_module_filename(m) ? nb_module_filename(m) : "<m>",
                            f->name ? f->name : "<f>", in->line, nm ? nm : "");
                    if (strict) {
                        free(bc); drop_sites(call_offs, call_tgts);
                        return -1;
                    }
                    li = 0;
                }
                emit_byte(&bc, &bc_len, &bc_cap, (unsigned char)(op == 8 ? 3 : 4));
                emit_u32_le(&bc, &bc_len, &bc_cap, li);
            } else {
                emit_byte(&bc, &bc_len, &bc_cap, op);
                emit_u32_le(&bc, &bc_len, &bc_cap, gi);
            }
            continue;
        }

        /* Memory offset operand (`load 4`): emit a prefix the interpreter
         * adds to the address of the next memory op. */
        if (in->okind == NB_OPR_MEMARG && in->arg.i32 != 0) {
            emit_byte(&bc, &bc_len, &bc_cap, 46);
            emit_u32_le(&bc, &bc_len, &bc_cap, in->arg.i32);
        }

        emit_byte(&bc, &bc_len, &bc_cap, op);

        if (!op_has_arg(op)) continue;

        int32_t arg = 0;
        if (nb_is(in->mnemonic, "call")) {
            /* Record call site, emit zero placeholder. */
            const char* target = (in->okind == NB_OPR_NAME)
                                  ? in->arg.nm.name : "";
            int off = (int)bc_len;
            void* nv1 = vpush(call_offs, &off);
            char* dup = strdup(target);
            void* nv2 = nv1 ? vpush(call_tgts, &dup) : NULL;
            if (!nv1 || !nv2) {
                free(dup);
                free(bc); drop_sites(call_offs, call_tgts);
                return -1;
            }
            call_offs = nv1;
            call_tgts = nv2;
            emit_u32_le(&bc, &bc_len, &bc_cap, 0);
            continue;
        }

        switch (in->okind) {
            case NB_OPR_I32:
            case NB_OPR_F32:
            case NB_OPR_MEMARG:
                arg = in->arg.i32;
                break;
            case NB_OPR_NAME: {
                const char* nm = in->arg.nm.name;
                /* For get/set/tee, resolve to local index. For push, may
                 * be a constant. Other name-arg ops were `call`, handled
                 * above. */
                if (nb_is(in->mnemonic, "get") ||
                    nb_is(in->mnemonic, "set") ||
                    nb_is(in->mnemonic, "tee")) {
                    arg = resolve_var(f, nm);
                    if (arg < 0) {
                        if (strict) {
                            free(bc); drop_sites(call_offs, call_tgts);
                            return -1;
                        }
                        arg = 0; /* permissive */
                    }
                } else if (nb_is(in->mnemonic, "push")) {
                    int32_t cv;
                    if (resolve_const(m, nm, &cv)) {
                        arg = cv;
                    } else {
                        if (strict) {
                            free(bc); drop_sites(call_offs, call_tgts);
                            return -1;
                        }
                        arg = 0;
                    }
                } else {
                    arg = 0;
                }
                break;
            }
            default:
                arg = 0;
                break;
        }
        emit_u32_le(&bc, &bc_len, &bc_cap, arg);
    }

    ef->bytecode = bc;
    ef->bytecode_len = bc_len;
    ef->n_call_sites = (int)vlen(call_offs);
    if (ef->n_call_sites > 0) {
        ef->call_offsets = malloc(sizeof(int) * ef->n_call_sites);
        ef->call_targets = malloc(sizeof(char*) * ef->n_call_sites);
        ef->call_targets_view = malloc(sizeof(const char*) * ef->n_call_sites);
        if (!ef->call_offsets || !ef->call_targets || !ef->call_targets_view) {
            free(ef->call_targets);       /* (nothing in it yet) */
            ef->call_targets = NULL;
            drop_sites(call_offs, call_tgts);
            return -1;
        }
        memcpy(ef->call_offsets, call_offs, sizeof(int) * ef->n_call_sites);
        for (int i = 0; i < ef->n_call_sites; i++) {
            ef->call_targets[i] = call_tgts[i];
            ef->call_targets_view[i] = call_tgts[i];
        }
    }
    vfree(call_offs);
    vfree(call_tgts);

    /* Populate cache */
    ef->cache.name = ef->name;
    ef->cache.param_count = ef->param_count;
    ef->cache.local_count = ef->local_count;
    ef->cache.returns = ef->returns;
    ef->cache.return_type = ef->return_type;
    ef->cache.param_types = ef->param_types;
    ef->cache.local_types = ef->local_types;
    ef->cache.bytecode = ef->bytecode;
    ef->cache.bytecode_len = ef->bytecode_len;
    ef->cache.n_call_sites = ef->n_call_sites;
    ef->cache.call_offsets = ef->call_offsets;
    ef->cache.call_targets = ef->call_targets_view;
    ef->cache.exported = f->exported ? 1 : 0;
    return 0;
}

/* ─── Public API ──────────────────────────────────────────────────────── */

static nb_bytecode* emit_all(const nb_module* m, int strict);
nb_bytecode* nb_emit_bytecode(const nb_module* m, int strict) {
    nb_bytecode* bc = emit_all(m, strict);
    vx_drop();          /* the table named a function of m: not kept past it */
    return bc;
}
static nb_bytecode* emit_all(const nb_module* m, int strict) {
    if (!m) return NULL;
    nb_bytecode* bc = calloc(1, sizeof(nb_bytecode));
    if (!bc) return NULL;
    bc->funcs = vec_new(sizeof(efunc));
    if (!bc->funcs) { free(bc); return NULL; }

    bc->n_data = nb_module_data_count(m);
    if (bc->n_data > 0) {
        bc->data_off   = calloc((size_t)bc->n_data, sizeof(uint32_t));
        bc->data_bytes = calloc((size_t)bc->n_data, sizeof(unsigned char*));
        bc->data_len   = calloc((size_t)bc->n_data, sizeof(int));
        if (!bc->data_off || !bc->data_bytes || !bc->data_len) {
            nb_bytecode_free(bc); return NULL;
        }
        for (int i = 0; i < bc->n_data; i++) {
            const nb_data* d = nb_module_data(m, i);
            bc->data_off[i] = d->offset;
            bc->data_len[i] = d->len + 1;            /* include the NUL */
            bc->data_bytes[i] = calloc(1, (size_t)d->len + 1);
            if (!bc->data_bytes[i]) { nb_bytecode_free(bc); return NULL; }
            memcpy(bc->data_bytes[i], d->bytes, (size_t)d->len);
        }
    }

    bc->n_globals = nb_module_global_count(m);
    if (bc->n_globals > 0) {
        bc->globals = calloc((size_t)bc->n_globals, sizeof(int32_t));
        if (!bc->globals) { vfree(bc->funcs); free(bc); return NULL; }
        for (int i = 0; i < bc->n_globals; i++) {
            const nb_global* g = nb_module_global(m, i);
            bc->globals[i] = g ? g->init : 0;
        }
    }

    const nb_meta* mm = nb_module_meta(m);
    if (mm) {
        bc->m_format  = dup_or_null(mm->format);
        bc->m_decoder = dup_or_null(mm->decoder);
        bc->m_init    = dup_or_null(mm->init);
        bc->meta.memory = mm->memory;
        if ((mm->format && !bc->m_format) || (mm->decoder && !bc->m_decoder) ||
            (mm->init && !bc->m_init)) { nb_bytecode_free(bc); return NULL; }
    }
    bc->meta.format = bc->m_format; bc->meta.decoder = bc->m_decoder; bc->meta.init = bc->m_init;
    int nx = nb_module_extern_count(m);
    if (nx > 0) {
        bc->externs = calloc((size_t)nx, sizeof(nb_extern));
        if (!bc->externs) { nb_bytecode_free(bc); return NULL; }
        for (int i = 0; i < nx; i++) {
            const nb_extern* ex = nb_module_extern(m, i);
            nb_extern* o = &bc->externs[bc->n_externs];
            if (!ex || !ex->name) continue;
            o->name = strdup(ex->name);
            if (!o->name) { nb_bytecode_free(bc); return NULL; }
            o->ret = ex->ret; o->n_params = ex->n_params; o->line = ex->line;
            o->str_mask = ex->str_mask; o->buf_mask = ex->buf_mask; o->out_mask = ex->out_mask;
            bc->n_externs++;
        }
    }

    int nf = nb_module_func_count(m);
    for (int i = 0; i < nf; i++) {
        const nb_func* f = nb_module_func(m, i);
        if (!f) continue;
        efunc ef = {0};
        if (emit_function(m, f, &ef, strict) != 0) {
            free(ef.name);
            free(ef.param_types);
            free(ef.local_types);
            free(ef.bytecode);
            free(ef.call_offsets);
            if (ef.call_targets) {
                for (int j = 0; j < ef.n_call_sites; j++) free(ef.call_targets[j]);
                free(ef.call_targets);
            }
            free((void*)ef.call_targets_view);
            if (strict) { nb_bytecode_free(bc); return NULL; }
            continue;
        }
        void* nv = vpush(bc->funcs, &ef);
        if (!nv) {
            free(ef.name);
            free(ef.param_types);
            free(ef.local_types);
            free(ef.bytecode);
            free(ef.call_offsets);
            if (ef.call_targets) {
                for (int j = 0; j < ef.n_call_sites; j++) free(ef.call_targets[j]);
                free(ef.call_targets);
            }
            free((void*)ef.call_targets_view);
            nb_bytecode_free(bc);
            return NULL;
        }
        bc->funcs = nv;
    }
    return bc;
}

void nb_bytecode_free(nb_bytecode* bc) {
    if (!bc) return;
    free(bc->globals);
    free(bc->m_format); free(bc->m_decoder); free(bc->m_init);
    for (int i = 0; i < bc->n_externs; i++) free((void*)bc->externs[i].name);
    free(bc->externs);
    if (bc->data_bytes)
        for (int i = 0; i < bc->n_data; i++) free(bc->data_bytes[i]);
    free(bc->data_bytes); free(bc->data_off); free(bc->data_len);
    int n = (int)vlen(bc->funcs);
    for (int i = 0; i < n; i++) {
        efunc* ef = &bc->funcs[i];
        free(ef->name);
        free(ef->param_types);
        free(ef->local_types);
        free(ef->bytecode);
        free(ef->call_offsets);
        if (ef->call_targets) {
            for (int j = 0; j < ef->n_call_sites; j++) free(ef->call_targets[j]);
            free(ef->call_targets);
        }
        free((void*)ef->call_targets_view);
    }
    vfree(bc->funcs);
    free(bc);
}

int nb_bytecode_func_count(const nb_bytecode* bc) {
    return bc ? (int)vlen(bc->funcs) : 0;
}
const nb_emitted_func* nb_bytecode_func(const nb_bytecode* bc, int i) {
    if (!bc || i < 0 || i >= (int)vlen(bc->funcs)) return NULL;
    return &bc->funcs[i].cache;
}
const nb_emitted_func* nb_bytecode_find(const nb_bytecode* bc, const char* name) {
    if (!bc || !name) return NULL;
    int n = (int)vlen(bc->funcs);
    for (int i = 0; i < n; i++)
        if (nb_is(bc->funcs[i].name, name)) return &bc->funcs[i].cache;
    return NULL;
}

/* ─── JSON serialization ──────────────────────────────────────────────── */

/* Simple growing string buffer */
typedef struct { char* buf; size_t len, cap; } sb;
static int sb_putc(sb* s, char c) {
    if (s->len + 1 >= s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 256;
        char* nb = realloc(s->buf, nc);
        if (!nb) return -1;
        s->buf = nb; s->cap = nc;
    }
    s->buf[s->len++] = c;
    s->buf[s->len] = 0;
    return 0;
}
static int sb_puts(sb* s, const char* str) {
    while (*str) if (sb_putc(s, *str++)) return -1;
    return 0;
}
static int sb_printf(sb* s, const char* fmt, ...) {
    char tmp[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return -1;
    if (n >= (int)sizeof(tmp)) {
        char* big = malloc(n + 1);
        if (!big) return -1;
        va_start(ap, fmt);
        vsnprintf(big, n + 1, fmt, ap);
        va_end(ap);
        int rc = sb_puts(s, big);
        free(big);
        return rc;
    }
    return sb_puts(s, tmp);
}
/* Write a JSON-escaped string. */
static int sb_putjsonstr(sb* s, const char* str) {
    if (sb_putc(s, '"')) return -1;
    for (const char* p = str; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { sb_putc(s, '\\'); sb_putc(s, c); }
        else if (c == '\n') sb_puts(s, "\\n");
        else if (c == '\r') sb_puts(s, "\\r");
        else if (c == '\t') sb_puts(s, "\\t");
        else if (c < 0x20)  sb_printf(s, "\\u%04x", c);
        else sb_putc(s, c);
    }
    return sb_putc(s, '"');
}

char* nb_bytecode_to_json(const nb_bytecode* bc) {
    if (!bc) return NULL;
    sb s = {0};
    sb_puts(&s, "{\n");
    int n = nb_bytecode_func_count(bc);
    for (int i = 0; i < n; i++) {
        const nb_emitted_func* f = nb_bytecode_func(bc, i);
        if (i > 0) sb_puts(&s, ",\n");
        sb_puts(&s, "  ");
        sb_putjsonstr(&s, f->name);
        sb_puts(&s, ": {\n    \"name\": ");
        sb_putjsonstr(&s, f->name);
        sb_printf(&s, ",\n    \"paramCount\": %d", f->param_count);
        sb_printf(&s, ",\n    \"localCount\": %d", f->local_count);
        sb_printf(&s, ",\n    \"returns\": %s", f->returns ? "true" : "false");
        sb_puts(&s, ",\n    \"returnType\": ");
        sb_putjsonstr(&s, f->returns ? nb_type_name(f->return_type) : "void");
        sb_puts(&s, ",\n    \"paramTypes\": [");
        for (int j = 0; j < f->param_count; j++) {
            if (j) sb_putc(&s, ',');
            sb_puts(&s, "\n      ");
            sb_putjsonstr(&s, nb_type_name(f->param_types[j]));
        }
        if (f->param_count) sb_puts(&s, "\n    ");
        sb_puts(&s, "]");
        sb_puts(&s, ",\n    \"localTypes\": [");
        for (int j = 0; j < f->local_count; j++) {
            if (j) sb_putc(&s, ',');
            sb_puts(&s, "\n      ");
            sb_putjsonstr(&s, nb_type_name(f->local_types[j]));
        }
        if (f->local_count) sb_puts(&s, "\n    ");
        sb_puts(&s, "]");
        sb_puts(&s, ",\n    \"bytecode\": \"");
        for (size_t j = 0; j < f->bytecode_len; j++)
            sb_printf(&s, "%02x", f->bytecode[j]);
        sb_puts(&s, "\"");
        sb_puts(&s, ",\n    \"callSites\": [");
        for (int j = 0; j < f->n_call_sites; j++) {
            if (j) sb_putc(&s, ',');
            sb_printf(&s, "\n      {\n        \"byteOffset\": %d",
                      f->call_offsets[j]);
            sb_puts(&s, ",\n        \"targetName\": ");
            sb_putjsonstr(&s, f->call_targets[j]);
            sb_puts(&s, "\n      }");
        }
        if (f->n_call_sites) sb_puts(&s, "\n    ");
        sb_puts(&s, "]\n  }");
    }
    sb_puts(&s, "\n}\n");
    return s.buf;
}

int nb_bytecode_global_count(const nb_bytecode* bc) {
    return bc ? bc->n_globals : 0;
}
int32_t nb_bytecode_global_init(const nb_bytecode* bc, int i) {
    return (bc && i >= 0 && i < bc->n_globals) ? bc->globals[i] : 0;
}

int nb_bytecode_data_count(const nb_bytecode* bc) { return bc ? bc->n_data : 0; }
int nb_bytecode_data(const nb_bytecode* bc, int i, uint32_t* off,
                     const unsigned char** bytes, int* len) {
    if (!bc || i < 0 || i >= bc->n_data) return -1;
    *off = bc->data_off[i]; *bytes = bc->data_bytes[i]; *len = bc->data_len[i];
    return 0;
}

const nb_bc_meta* nb_bytecode_meta(const nb_bytecode* bc) { return bc ? &bc->meta : NULL; }
int nb_bytecode_extern_count(const nb_bytecode* bc) { return bc ? bc->n_externs : 0; }
const nb_extern* nb_bytecode_extern(const nb_bytecode* bc, int i) {
    return (bc && i >= 0 && i < bc->n_externs) ? &bc->externs[i] : NULL;
}

/* ─── The written form ────────────────────────────────────────────────
 * A module's bytecode as plain bytes, so one side can make it and
 * another run it (the loader as a module: nb_bytecode_write there,
 * nb_bytecode_read in the kernel). Numbers are 32 bits, low byte first.
 * A text is its length and its bytes; length 0xFFFFFFFF: no text.
 *   "NBW1"
 *   format decoder init (texts), memory
 *   externs: count; each name, ret, params, str buf out masks, line
 *   functions: count; each name, exported, params, locals, returns,
 *     return type, a byte a param type, a byte a local type, the code's
 *     length and bytes, call sites: count; each offset, target
 *   globals: count; each first value
 *   data: count; each offset, length, bytes
 *   "NBWE"
 * The reader believes no count or length: each is held against the
 * bytes that are left. */
typedef struct { unsigned char* b; size_t len, cap; int bad; } wr;
static void w_bytes(wr* w, const void* p, size_t n) {
    if (w->bad) return;
    if (w->len + n > w->cap) {
        size_t nc = w->cap ? w->cap : 4096;
        while (nc < w->len + n) nc *= 2;
        unsigned char* nb = realloc(w->b, nc);
        if (!nb) { w->bad = 1; return; }
        w->b = nb; w->cap = nc;
    }
    if (n) memcpy(w->b + w->len, p, n);
    w->len += n;
}
static void w_u32(wr* w, uint32_t v) {
    unsigned char t[4] = { (unsigned char)v, (unsigned char)(v >> 8),
                           (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    w_bytes(w, t, 4);
}
static void w_str(wr* w, const char* s) {
    if (!s) { w_u32(w, 0xFFFFFFFFu); return; }
    size_t n = strlen(s);
    w_u32(w, (uint32_t)n);
    w_bytes(w, s, n);
}

unsigned char* nb_bytecode_write(const nb_bytecode* bc, size_t* len) {
    if (!bc || !len) return NULL;
    wr w = {0};
    w_bytes(&w, "NBW1", 4);
    w_str(&w, bc->meta.format); w_str(&w, bc->meta.decoder); w_str(&w, bc->meta.init);
    w_u32(&w, (uint32_t)bc->meta.memory);
    w_u32(&w, (uint32_t)bc->n_externs);
    for (int i = 0; i < bc->n_externs; i++) {
        const nb_extern* ex = &bc->externs[i];
        w_str(&w, ex->name);
        w_u32(&w, (uint32_t)ex->ret); w_u32(&w, (uint32_t)ex->n_params);
        w_u32(&w, ex->str_mask); w_u32(&w, ex->buf_mask); w_u32(&w, ex->out_mask);
        w_u32(&w, (uint32_t)ex->line);
    }
    int nf = (int)vlen(bc->funcs);
    w_u32(&w, (uint32_t)nf);
    for (int i = 0; i < nf; i++) {
        const efunc* f = &bc->funcs[i];
        w_str(&w, f->name);
        w_u32(&w, (uint32_t)f->cache.exported);
        w_u32(&w, (uint32_t)f->param_count); w_u32(&w, (uint32_t)f->local_count);
        w_u32(&w, (uint32_t)f->returns); w_u32(&w, (uint32_t)f->return_type);
        for (int j = 0; j < f->param_count; j++) { unsigned char t = (unsigned char)f->param_types[j]; w_bytes(&w, &t, 1); }
        for (int j = 0; j < f->local_count; j++) { unsigned char t = (unsigned char)f->local_types[j]; w_bytes(&w, &t, 1); }
        w_u32(&w, (uint32_t)f->bytecode_len);
        w_bytes(&w, f->bytecode, f->bytecode_len);
        w_u32(&w, (uint32_t)f->n_call_sites);
        for (int j = 0; j < f->n_call_sites; j++) {
            w_u32(&w, (uint32_t)f->call_offsets[j]);
            w_str(&w, f->call_targets[j]);
        }
    }
    w_u32(&w, (uint32_t)bc->n_globals);
    for (int i = 0; i < bc->n_globals; i++) w_u32(&w, (uint32_t)bc->globals[i]);
    w_u32(&w, (uint32_t)bc->n_data);
    for (int i = 0; i < bc->n_data; i++) {
        w_u32(&w, bc->data_off[i]);
        w_u32(&w, (uint32_t)bc->data_len[i]);
        w_bytes(&w, bc->data_bytes[i], (size_t)bc->data_len[i]);
    }
    w_bytes(&w, "NBWE", 4);
    if (w.bad) { free(w.b); return NULL; }
    *len = w.len;
    return w.b;
}

typedef struct { const unsigned char* b; size_t len, at; int bad; } rd;
static uint32_t r_u32(rd* r) {
    if (r->bad || r->len - r->at < 4) { r->bad = 1; return 0; }
    const unsigned char* p = r->b + r->at;
    r->at += 4;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
/* a count of things each at least `each` bytes long: no more than fit */
static int r_count(rd* r, size_t each) {
    uint32_t n = r_u32(r);
    if (r->bad || n > (r->len - r->at) / each) { r->bad = 1; return 0; }
    return (int)n;
}
static const unsigned char* r_bytes(rd* r, size_t n) {
    if (r->bad || n > r->len - r->at) { r->bad = 1; return NULL; }
    const unsigned char* p = r->b + r->at;
    r->at += n;
    return p;
}
/* a text: malloc'd; *out NULL for "no text" */
static void r_str(rd* r, char** out, int must) {
    *out = NULL;
    uint32_t n = r_u32(r);
    if (r->bad) return;
    if (n == 0xFFFFFFFFu) { if (must) r->bad = 1; return; }
    const unsigned char* p = r_bytes(r, n);
    if (!p && n) return;
    char* s = malloc((size_t)n + 1);
    if (!s) { r->bad = 1; return; }
    if (n) memcpy(s, p, n);
    s[n] = 0;
    if (strlen(s) != n) { free(s); r->bad = 1; return; }   /* a 0 inside */
    *out = s;
}
static int r_type(uint32_t t) { return t <= NB_T_F64; }

nb_bytecode* nb_bytecode_read(const unsigned char* bytes, size_t len) {
    if (!bytes || len < 8 || memcmp(bytes, "NBW1", 4) != 0) return NULL;
    nb_bytecode* bc = calloc(1, sizeof(nb_bytecode));
    if (!bc) return NULL;
    bc->funcs = vec_new(sizeof(efunc));
    if (!bc->funcs) { free(bc); return NULL; }
    rd r = { bytes, len, 4, 0 };
    r_str(&r, &bc->m_format, 0); r_str(&r, &bc->m_decoder, 0); r_str(&r, &bc->m_init, 0);
    bc->meta.format = bc->m_format; bc->meta.decoder = bc->m_decoder; bc->meta.init = bc->m_init;
    bc->meta.memory = (int)r_u32(&r);
    if (bc->meta.memory < 0) r.bad = 1;

    int nx = r_count(&r, 28);
    if (nx > 0) {
        bc->externs = calloc((size_t)nx, sizeof(nb_extern));
        if (!bc->externs) r.bad = 1;
    }
    for (int i = 0; i < nx && !r.bad; i++) {
        nb_extern* o = &bc->externs[i];
        char* nm = NULL;
        r_str(&r, &nm, 1);
        o->name = nm;
        bc->n_externs = i + 1;
        uint32_t ret = r_u32(&r), np = r_u32(&r);
        o->str_mask = r_u32(&r); o->buf_mask = r_u32(&r); o->out_mask = r_u32(&r);
        o->line = (int)r_u32(&r);
        if (!r_type(ret) || np > 32) r.bad = 1;
        o->ret = (nb_type)ret; o->n_params = (int)np;
    }

    int nf = r_count(&r, 32);
    for (int i = 0; i < nf && !r.bad; i++) {
        efunc ef = {0};
        r_str(&r, &ef.name, 1);
        uint32_t exported = r_u32(&r), np = r_u32(&r), nl = r_u32(&r);
        uint32_t returns = r_u32(&r), rt = r_u32(&r);
        if (!r_type(rt) || returns > 1 || np > r.len - r.at || nl > r.len - r.at) r.bad = 1;
        if (!r.bad) {
            ef.param_count = (int)np; ef.local_count = (int)nl;
            ef.returns = (int)returns; ef.return_type = (nb_type)rt;
            ef.param_types = calloc(np ? np : 1, sizeof(nb_type));
            ef.local_types = calloc(nl ? nl : 1, sizeof(nb_type));
            const unsigned char* pt = r_bytes(&r, np);
            const unsigned char* lt = r_bytes(&r, nl);
            if (!ef.param_types || !ef.local_types || r.bad) r.bad = 1;
            else {
                for (uint32_t j = 0; j < np; j++) { if (!r_type(pt[j])) r.bad = 1; ef.param_types[j] = (nb_type)pt[j]; }
                for (uint32_t j = 0; j < nl; j++) { if (!r_type(lt[j])) r.bad = 1; ef.local_types[j] = (nb_type)lt[j]; }
            }
        }
        uint32_t bl = r_u32(&r);
        const unsigned char* code = r_bytes(&r, bl);
        if (!r.bad) {
            ef.bytecode = malloc(bl ? bl : 1);
            if (!ef.bytecode) r.bad = 1;
            else { if (bl) memcpy(ef.bytecode, code, bl); ef.bytecode_len = bl; }
        }
        int nc = r_count(&r, 8);
        if (!r.bad && nc > 0) {
            ef.call_offsets = calloc((size_t)nc, sizeof(int));
            ef.call_targets = calloc((size_t)nc, sizeof(char*));
            ef.call_targets_view = calloc((size_t)nc, sizeof(const char*));
            if (!ef.call_offsets || !ef.call_targets || !ef.call_targets_view) r.bad = 1;
        }
        for (int j = 0; j < nc && !r.bad; j++) {
            uint32_t off = r_u32(&r);
            /* the 4 bytes a call site names must lie in the code */
            if (r.bad || bl < 4 || off > bl - 4) r.bad = 1;
            ef.call_offsets[j] = (int)off;
            ef.n_call_sites = j + 1;
            r_str(&r, &ef.call_targets[j], 1);
            ef.call_targets_view[j] = ef.call_targets[j];
        }
        ef.cache.exported = exported ? 1 : 0;
        void* nv = r.bad ? NULL : vpush(bc->funcs, &ef);
        if (!nv) {
            r.bad = 1;
            free(ef.name); free(ef.param_types); free(ef.local_types); free(ef.bytecode);
            free(ef.call_offsets);
            if (ef.call_targets) {
                for (int j = 0; j < ef.n_call_sites; j++) free(ef.call_targets[j]);
                free(ef.call_targets);
            }
            free((void*)ef.call_targets_view);
            break;
        }
        bc->funcs = nv;
    }
    /* the views point into the list, which moved as it grew */
    for (int i = 0; i < (int)vlen(bc->funcs); i++) {
        efunc* f = &bc->funcs[i];
        int ex = f->cache.exported;
        f->cache.name = f->name;
        f->cache.param_count = f->param_count; f->cache.local_count = f->local_count;
        f->cache.returns = f->returns; f->cache.return_type = f->return_type;
        f->cache.param_types = f->param_types; f->cache.local_types = f->local_types;
        f->cache.bytecode = f->bytecode; f->cache.bytecode_len = f->bytecode_len;
        f->cache.n_call_sites = f->n_call_sites;
        f->cache.call_offsets = f->call_offsets; f->cache.call_targets = f->call_targets_view;
        f->cache.exported = ex;
    }

    int ng = r_count(&r, 4);
    if (!r.bad && ng > 0) {
        bc->globals = calloc((size_t)ng, sizeof(int32_t));
        if (!bc->globals) r.bad = 1;
        else { bc->n_globals = ng; for (int i = 0; i < ng; i++) bc->globals[i] = (int32_t)r_u32(&r); }
    }
    int nd = r_count(&r, 8);
    if (!r.bad && nd > 0) {
        bc->data_off   = calloc((size_t)nd, sizeof(uint32_t));
        bc->data_bytes = calloc((size_t)nd, sizeof(unsigned char*));
        bc->data_len   = calloc((size_t)nd, sizeof(int));
        if (!bc->data_off || !bc->data_bytes || !bc->data_len) r.bad = 1;
        else bc->n_data = nd;
    }
    for (int i = 0; i < nd && !r.bad; i++) {
        bc->data_off[i] = r_u32(&r);
        uint32_t dl = r_u32(&r);
        const unsigned char* p = r_bytes(&r, dl);
        if (r.bad || dl > 0x7FFFFFFFu) { r.bad = 1; break; }
        bc->data_bytes[i] = malloc(dl ? dl : 1);
        if (!bc->data_bytes[i]) { r.bad = 1; break; }
        if (dl) memcpy(bc->data_bytes[i], p, dl);
        bc->data_len[i] = (int)dl;
    }
    const unsigned char* e = r_bytes(&r, 4);
    if (r.bad || !e || memcmp(e, "NBWE", 4) != 0 || r.at != r.len) { nb_bytecode_free(bc); return NULL; }
    return bc;
}
