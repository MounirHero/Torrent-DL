#include <stdio.h>
#include <string.h>
#include "pp_classics.h"
int main(int c, char **v) {
    if (!strcmp(v[1], "sfo")) return pp_sfo_write(v[2], v[3], v[4], v[5]);
    struct pp_classic_info i; int r = pp_classic_probe(v[1], &i, c > 2 ? v[2] : NULL);
    printf("rc=%d platform=%d id=%s title=[%s] encrypted=%d cue=%s\n", r, i.platform, i.game_id, i.title, i.encrypted, i.cue[0] ? "yes" : "no"); return 0; }
int build_main(int c, char **v);
