#include <stdio.h>
#include <stdint.h>
#include "ampr_backend.h"
static int canc(void *c) { (void)c; return 0; }
static void ph(void *c, const char *p) { (void)c; printf("phase: %s\n", p); }
static void pr(void *c, uint64_t d, uint64_t t) { (void)c; (void)d; (void)t; }
static void lg(void *c, const char *l) { (void)c; (void)l; }
int main(int argc, char **argv) {
    ampr_backend_callbacks cb = {0, canc, ph, pr, lg}; char err[512] = "";
    int rc = ampr_backend_pack_game(argv[1], argv[2], 7, argv[3], NULL, &cb, err, sizeof err);
    printf("rc %d err '%s'\n", rc, err); return rc != 0;
}
