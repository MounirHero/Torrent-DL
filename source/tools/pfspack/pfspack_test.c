#include <stdio.h>
#include <stdlib.h>
#include "pp_pfs_pack.h"
int main(int c, char **v) { pp_pfs_stats st; char err[256] = ""; char nm[256]; pp_pfs_inner_name(v[1], nm, sizeof nm);
    int rc = pp_pfs_pack_file(v[1], v[2], NULL, 1, atoll(v[3]), NULL, NULL, NULL, &st, err, sizeof err);
    printf("rc %d inner %s compressed %d stored %llu image %llu %s\n", rc, nm, st.compressed, (unsigned long long)st.stored_size, (unsigned long long)st.image_size, err); return rc; }
