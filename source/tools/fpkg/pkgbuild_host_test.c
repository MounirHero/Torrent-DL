/* host test for src/ppcore/pp_pkg_build.c:
 *   gcc -O2 -I src/ppcore -o pkgb tools/fpkg/pkgbuild_host_test.c src/ppcore/pp_pkg_build.c -lz -lpthread
 *   ./pkgb <app_dir> <out.pkg> <time> <compat 0|1> [target=source[:z] ...]   (:z = compress) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pp_pkg_build.h"
static void prog(void *c, int st, uint64_t d, uint64_t t) { (void)c; if (d == t) fprintf(stderr, "stage %d done (%llu)\n", st, (unsigned long long)t); }
int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage\n"); return 2; }
    char e[256];
    if (pp_pkg_selftest(e, sizeof e)) { fprintf(stderr, "selftest: %s\n", e); return 1; }
    pp_pkg_extra x[16]; int nx = 0;
    for (int i = 5; i < argc && nx < 16; ++i) {
        char *eq = strchr(argv[i], '='); if (!eq) continue; *eq = 0;
        char *src = eq + 1, *z = strrchr(src, ':'); int comp = 0;
        if (z && !strcmp(z, ":z")) { *z = 0; comp = 1; }
        x[nx++] = (pp_pkg_extra){argv[i], src, comp};
    }
    pp_pkg_opts o; memset(&o, 0, sizeof o);
    o.app_dir = argv[1]; o.out_pkg = argv[2]; o.time = atoll(argv[3]); o.compat = atoi(argv[4]);
    o.extra = x; o.nextra = nx; o.threads = 4; o.progress = prog;
    pp_pkg_result r;
    int rc = pp_pkg_build(&o, &r, e, sizeof e);
    if (rc) { fprintf(stderr, "build failed (%d): %s\n", rc, e); return 1; }
    printf("ok %s raw=%llu image=%llu stored=%llu pkg=%llu\n", r.content_id, (unsigned long long)r.raw_bytes,
           (unsigned long long)r.image_bytes, (unsigned long long)r.stored_bytes, (unsigned long long)r.pkg_bytes);
    return 0;
}
