#include <stdio.h>
#include <string.h>
#include "pp_pkg.h"
int main(int c, char **v) {
    struct pp_pkg_info p; char err[128];
    if (pp_pkg_open(v[1], &p, err, sizeof err)) { printf("open error: %s\n", err); return 1; }
    printf("kind=%d cid=%s entries=%d pfs=%llu+%llu fih_signed=%d\n", p.kind, p.content_id, p.nentries, p.pfs_offset, p.pfs_size, p.fih_signed);
    for (int i = 0; i < p.nentries; ++i) printf("  %04x %-18s %6u %s\n", p.entries[i].id, p.entries[i].name, p.entries[i].size, p.entries[i].encrypted ? "enc" : "");
    struct pp_pkg_check ck[32]; int n = pp_pkg_verify(v[1], &p, c > 2, NULL, NULL, ck, 32);
    for (int i = 0; i < n; ++i) printf("  [%s] %-32s %s\n", ck[i].status == 1 ? " OK " : ck[i].status == 0 ? "FAIL" : " -- ", ck[i].name, ck[i].note);
    if (c > 3) { int w = pp_pkg_extract_plain(v[1], &p, v[3], err, sizeof err); printf("extracted %d plain entries\n", w); }
    pp_pkg_free(&p); return 0; }
