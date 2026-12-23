#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "nb_parse.h"
#include "nb_emit_bytecode.h"
int main(int c, char** v) {
    if (c != 3) return 1;
    FILE* f = fopen(v[1], "rb"); if (!f) return 2;
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f);
    char* t = calloc((size_t)n + 1, 1); if (fread(t, 1, (size_t)n, f) != (size_t)n) return 2; fclose(f);
    nb_module* m = nb_parse(t, v[1]);
    if (!m || nb_module_error_count(m)) { fprintf(stderr, "%s: parse errors\n", v[1]); return 3; }
    nb_bytecode* bc = nb_emit_bytecode(m, 1); if (!bc) { fprintf(stderr, "%s: no bytecode\n", v[1]); return 4; }
    size_t len = 0; unsigned char* b = nb_bytecode_write(bc, &len); if (!b) return 5;
    f = fopen(v[2], "wb"); fwrite(b, 1, len, f); fclose(f);
    return 0;
}
