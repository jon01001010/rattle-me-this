/* Runs a loader on this computer and writes every table that the loop runs on into a folder. loads.sh does it for the loader of
 * pi/screen and for the one before it (loads_old.c), on the same modules, and compares the two folders. What a table holds is written
 * field by field: what lies between fields, and unused variants, is not compared. */
#include <stdio.h>
#include <stdlib.h>
#include "glue.h"
extern uint8_t code[]; extern uint32_t ends[], elses[]; extern uint64_t code_n; extern machine_Func funcs[]; extern uint64_t funcs_n;
extern machine_Host hosts[]; extern uint32_t host_names[]; extern uint64_t hosts_n; extern registry_Module modules[]; extern gate_Place places[];
extern clamp_Count counts[]; extern uint64_t pages[]; extern whole_Bridge bridges[]; extern uint64_t kinds_at[], offers_n, kinds_n, maps_n, globals_n;
extern bridge_Kind kinds[]; extern core_option_Option_of_usize maps[]; extern memory_Frame frames[]; extern uint8_t bytes[]; extern uint32_t globals[];
void say(const char* t) { fputs(t, stdout); }
void say_bytes(const uint8_t* t, size_t n) { fwrite(t, 1, n, stdout); }
void say_number(uint64_t v) { printf("%lu", (unsigned long)v); }
void say_signed(int64_t v) { printf("%ld", (long)v); }
void hex(uint64_t v) { printf("%lx", (unsigned long)v); }
uint64_t milliseconds(void) { return 0; }
_Noreturn void stop(void) { printf("STOP\n"); exit(3); }
static int32_t some(const struct call* c, int op) { (void)c; return op; }
service_fn service_find(const uint8_t* name, size_t len, int* op) { *op = (int)len; return len % 3 == 0 ? some : NULL; }
int32_t stub_answer(const uint8_t* name, size_t len) { return (int32_t)name[len - 1]; }
int header_get(const struct module* m, const char* key, char* to, size_t max) { (void)m; (void)key; (void)to; (void)max; return -1; }
static const char* dir;
static void out(const char* name, const void* p, size_t n) {
    char path[600]; snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE* f = fopen(path, "wb"); fwrite(p, 1, n, f); fclose(f);
}
#define T(x, n) out(#x, x, sizeof(x[0]) * (n))
int main(int c, char** v) {
    (void)c; dir = v[1];
    load_all();
    T(code, code_n); T(ends, code_n); T(elses, code_n); T(host_names, hosts_n); T(pages, mods_n); T(numbers, offers_n); T(kinds_at, offers_n); T(globals, globals_n);
    char path[600]; snprintf(path, sizeof path, "%s/tables.txt", dir); FILE* f = fopen(path, "w");
    for (size_t i = 0; i < funcs_n; i++) fprintf(f, "func %zu %lu %lu %lu %lu %d %d\n", i, funcs[i].f0, funcs[i].f1, funcs[i].f2, funcs[i].f3, funcs[i].f4, funcs[i].f5);
    for (size_t i = 0; i < hosts_n; i++) fprintf(f, "host %zu %lu %d\n", i, hosts[i].f0, hosts[i].f1);
    for (size_t i = 0; i < mods_n; i++) { whole_Program p = progs[i]; fprintf(f, "prog %zu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %d\n", i, p.f0, p.f1, p.f2, p.f3, p.f4, p.f5, p.f6, p.f7, p.f8, p.f9, p.f10);
        fprintf(f, "module %zu %u %u %u %u %u\n", i, modules[i].f0, modules[i].f1.tag, modules[i].f2.f0.tag, modules[i].f2.f1, modules[i].f3);
        fprintf(f, "place %zu %u %u\n", i, places[i].tag, places[i].u.v1.f0); fprintf(f, "count %zu %u %u\n", i, counts[i].f0, counts[i].f1);
        fprintf(f, "bridge %zu %lu %lu\n", i, bridges[i].f0, bridges[i].f1); }
    for (size_t i = 0; i < offers_n; i++) fprintf(f, "offer %zu %lu %u shape %u %d %d\n", i, functions[i].f0, functions[i].f1, shapes[i].f0, shapes[i].f1, shapes[i].f2);
    for (size_t i = 0; i < kinds_n; i++) fprintf(f, "kind %zu %u\n", i, kinds[i].tag);
    for (size_t i = 0; i < maps_n; i++) if (maps[i].tag) fprintf(f, "map %zu %lu\n", i, maps[i].u.v1.f0);
    size_t held = 0;
    for (size_t i = 0; i < FRAMES; i++) if (frames[i].tag) { held = i + 1; fprintf(f, "frame %zu %lu %lu\n", i, frames[i].u.v1.f0, frames[i].u.v1.f1); }
    for (size_t i = 0; i < services_n; i++) { struct service s = services[i]; fprintf(f, "service %zu %.*s %d %d %d %u %u %d\n", i, (int)s.name_len, s.name, s.fn != NULL, s.op, s.kind, s.params, s.returns, s.answer); }
    for (uint32_t id = 1; id < NAMES; id++) { size_t n; const char* t = name_text(id, &n); if (!t) break; if (!n) break; fprintf(f, "name %u %.*s %ld\n", id, (int)n, t, function_named(id)); }
    for (size_t i = 1; i < mods_n; i++) { fprintf(f, "start %zu %ld", i, init_function(i));
        struct module* m = &mods[i]; built_Built b = m->built; fprintf(f, " built %u %lu %lu %lu %lu %lu %lu id %u name %.*s foot %zu\n", b.f3, b.f4, b.f5, b.f6, b.f7, b.f8, b.f9, m->name_id, (int)m->name_len, m->name, m->footer); }
    fprintf(f, "used code %lu funcs %lu hosts %lu mods %zu offers %lu kinds %lu maps %lu globals %lu services %zu\n", code_n, funcs_n, hosts_n, mods_n, offers_n, kinds_n, maps_n, globals_n, services_n);
    fclose(f);
    out("bytes", bytes, held * 4096);
    return 0;
}
_Noreturn void rt_fault(void) { printf("FAULT\n"); abort(); }
_Noreturn void rt_abort(int kind) { printf("ABORT %d\n", kind); exit(4); }
