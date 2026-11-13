#include <stdio.h>
#include <stdlib.h>
#include "pp_hash.h"
int main(int c, char **v) {  /* hcli <file> <chunk>: prints sha256 and sha3-256, fed in uneven chunks */
    FILE *f = fopen(v[1], "rb"); size_t ch = (size_t)atoi(v[2]); unsigned char *b = malloc(ch); size_t n;
    struct pp_sha256 a; struct pp_sha3 s; pp_sha256_init(&a); pp_sha3_256_init(&s);
    while ((n = fread(b, 1, ch, f)) > 0) { pp_sha256_update(&a, b, n); pp_sha3_256_update(&s, b, n); }
    unsigned char o1[32], o2[32]; pp_sha256_final(&a, o1); pp_sha3_256_final(&s, o2);
    for (int i = 0; i < 32; ++i) printf("%02x", o1[i]); printf(" ");
    for (int i = 0; i < 32; ++i) printf("%02x", o2[i]); printf("\n"); return 0; }
