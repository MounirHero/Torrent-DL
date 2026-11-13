#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pp_game_patch.h"
#include "pp_game_patch_apply.h"
int main(int c, char **v) {
    FILE *f = fopen(v[1], "rb"); fseek(f, 0, 2); long n = ftell(f); fseek(f, 0, 0); char *x = calloc(1, n + 1); fread(x, 1, n, f); fclose(f);
    gp_strip_comments(x);
    for (int e = 0; e < gp_count(x); ++e) {
        pp_gp_rec *r = NULL; char err[256];
        int k = pp_gp_resolve(x, e, v[2], "01.000.000", "01.00", &r, err, sizeof err);
        if (k < 0) { printf("%d refused\n", e); fprintf(stderr, "  entry %d: %s\n", e, err); continue; }
        printf("%d", e); for (int i = 0; i < k; ++i) { printf(" %llx:", (unsigned long long)r[i].off); for (int b = 0; b < r[i].len; ++b) printf("%02x", r[i].v[b]); } printf("\n");
        free(r);
    }
    return 0;
}
