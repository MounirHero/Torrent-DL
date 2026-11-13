/* decodes every Windows-kit entry of the build's table from wine-N.pak exactly as app_paths.c does, checks CRC and bytes */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "LzmaDec.h"
#include "zlib.h"
static void *a_(ISzAllocPtr p, size_t n) { (void)p; return malloc(n); }
static void f_(ISzAllocPtr p, void *x) { (void)p; free(x); }
int main(int argc, char **argv)
{
    FILE *t = fopen(argv[1], "r"); /* lines: name vol off csize size crc codec */
    const char *build = argv[2], *kit = argv[3];
    char name[1024]; int vol, codec; unsigned long off, cs, sz, crc; int n = 0, bad = 0;
    while (fscanf(t, "%1023s %d %lu %lu %lu %lu %d", name, &vol, &off, &cs, &sz, &crc, &codec) == 7)
    {
        char path[1200]; snprintf(path, sizeof path, "%s/wine-%d.pak", build, vol);
        FILE *p = fopen(path, "rb"); unsigned char *src = malloc(cs ? cs : 1), *dst = malloc(sz ? sz : 1);
        fseek(p, (long)off, SEEK_SET); fread(src, 1, cs, p); fclose(p);
        int ok;
        if (codec == 2) { ISzAlloc al = {a_, f_}; SizeT o = sz, i = cs - 13; ELzmaStatus st;
            ok = LzmaDecode(dst, &o, src + 13, &i, src, LZMA_PROPS_SIZE, LZMA_FINISH_ANY, &st, &al) == SZ_OK && o == sz; }
        else { memcpy(dst, src, sz); ok = cs == sz; }
        ok = ok && (crc32(0, dst, (uInt)sz) == crc);
        for (char *c = name; *c; ++c) if (*c == 0x3f) *c = 0x20;
        snprintf(path, sizeof path, "%s/%s", kit, name);
        FILE *k = fopen(path, "rb"); unsigned char *orig = malloc(sz ? sz : 1);
        ok = ok && k && fread(orig, 1, sz, k) == sz && memcmp(orig, dst, sz) == 0;
        if (k) fclose(k);
        if (!ok && bad++ < 5) fprintf(stderr, "BAD %s\n", name);
        free(src); free(dst); free(orig); ++n;
    }
    printf("winepak: %d files decoded, %d bad\n", n, bad);
    return bad != 0;
}
