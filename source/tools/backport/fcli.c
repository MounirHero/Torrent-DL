#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pp_fakelib.h"
static unsigned char *rd(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); fseek(f, 0, 2); *n = (size_t)ftell(f); fseek(f, 0, 0); unsigned char *b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
int main(int c, char **v) {
    char err[200]; size_t n, m, pn; unsigned char *o;
    if (!strcmp(v[1], "fself")) { unsigned char *e = rd(v[2], &n); if (pp_make_fself(e, n, NULL, &o, &m, err, 200)) { puts(err); return 1; } FILE *f = fopen(v[3], "wb"); fwrite(o, 1, m, f); fclose(f); return 0; }
    if (!strcmp(v[1], "bps")) { unsigned char *s = rd(v[2], &n), *p = rd(v[3], &pn); int r = pp_bps_apply(s, n, p, pn, &o, &m, err, 200); if (r) { printf("rc %d: %s\n", r, err); return 1; } FILE *f = fopen(v[4], "wb"); fwrite(o, 1, m, f); fclose(f); return 0; }
    if (!strcmp(v[1], "prep")) { char rep[4000]; int k = pp_fakelib_prepare(v[2], v[3], v[4], 0x07000038, 0x10590001, rep, sizeof rep); printf("made %d\n%s", k, rep); return 0; }
    return 2; }
