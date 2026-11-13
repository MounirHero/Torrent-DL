#include <stdio.h>
#include "pp_fpkg.h"
int main(int c, char **v) { char e[256] = ""; int r = pp_fpkg_inner_image(v[1], v[2], NULL, NULL, NULL, NULL, e, sizeof e); printf("rc %d %s\n", r, e); return r; }
