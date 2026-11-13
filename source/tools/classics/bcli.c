#include <stdio.h>
#include <stdlib.h>
#include "pp_classics.h"
/* bcli <platform 1|2|3> <template> <disc> <out_dir> <title> <title_id> <game_id> [cue] */
int main(int c, char **v) {
    struct pp_classic_opts o = {atoi(v[1]), v[2], v[3], c > 8 ? v[8] : NULL, "/tmp/cov/icon0.png", "/tmp/cov/pic0.png", v[4], v[5], v[6], v[7]};
    char err[256] = ""; int r = pp_classic_build(&o, NULL, NULL, err, sizeof err);
    printf("build rc=%d %s\n", r, err); return r; }
