#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>
#define MAX_BYTES 64
#define MAX_PATCH 512
static void elog(const char *fmt, ...) { va_list ap; va_start(ap, fmt); printf("  [engine] "); vprintf(fmt, ap); va_end(ap); printf("\n"); }
#pragma pack(push, 1)
typedef struct { char magic[4]; uint32_t version; char title_id[16]; uint32_t patch_count; } pct_header;
typedef struct { uint16_t module; uint16_t len; uint64_t offset; uint8_t on[MAX_BYTES]; } pct_patch_v1;
/* v1.004: format 2 also carries the ORIGINAL bytes - used to verify (and find) the address before writing */
typedef struct { uint16_t module; uint16_t len; uint64_t offset; uint8_t on[MAX_BYTES]; uint16_t off_len, pad; uint8_t off[MAX_BYTES]; } pct_patch;
#pragma pack(pop)

typedef struct { pct_patch p; uint8_t saved[MAX_BYTES]; int applied; uint64_t addr; } live_patch;

static live_patch g_live[MAX_PATCH];
static int g_live_n;
static char g_cur_title[16];
static int g_cur_pid;
static time_t g_cur_mtime;

static int g_fail_logged; static char g_cur_title[16];
static void rd16(const uint8_t *b, uint16_t *v) { memcpy(v, b, 2); }
static void rd64(const uint8_t *b, uint64_t *v) { memcpy(v, b, 8); }
static int parse_record(const uint8_t *r, size_t rec, pct_patch *p)
{
    memset(p, 0, sizeof *p);
    switch (rec)
    {
    case 144: memcpy(p, r, 144); return 1;                                         /* v2 packed (current) */
    case 152: rd16(r, &p->module); rd16(r + 2, &p->len); rd64(r + 8, &p->offset);  /* v2 unpacked (old PS Play) */
              memcpy(p->on, r + 16, MAX_BYTES); rd16(r + 80, &p->off_len); memcpy(p->off, r + 84, MAX_BYTES); return 1;
    case 76:  rd16(r, &p->module); rd16(r + 2, &p->len); rd64(r + 4, &p->offset); memcpy(p->on, r + 12, MAX_BYTES); return 1;  /* v1 packed */
    case 80:  rd16(r, &p->module); rd16(r + 2, &p->len); rd64(r + 8, &p->offset); memcpy(p->on, r + 16, MAX_BYTES); return 1;  /* v1 unpacked */
    default:  return 0;
    }
}
/* read <title>.pct into g_live; returns 1 on change */
static int load_table(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    pct_header h;
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, "PPCT", 4) != 0) { fclose(f); return 0; }
    struct stat fst;
    if (fstat(fileno(f), &fst) != 0 || h.patch_count == 0) { fclose(f); return 0; }
    const size_t rec = (size_t)(fst.st_size - (off_t)sizeof h) / h.patch_count;
    const int layout_ok = (size_t)fst.st_size == sizeof h + rec * h.patch_count &&
                          (h.version >= 2 ? (rec == 144 || rec == 152) : (rec == 76 || rec == 80));
    g_live_n = 0;
    g_fail_logged = 0;
    elog("table %s: %u patches, version %u, %zu-byte records%s", path, h.patch_count, h.version, rec,
         rec == 152 || rec == 80 ? " (old unpacked layout - read with its own offsets)" : "");
    if (!layout_ok) { elog("table %s: unknown layout (size %lld) - nothing loaded", path, (long long)fst.st_size); fclose(f); return 0; }
    for (uint32_t i = 0; i < h.patch_count && g_live_n < MAX_PATCH; i++)
    {
        uint8_t r[160];
        pct_patch p;
        if (fread(r, rec, 1, f) != 1 || !parse_record(r, rec, &p)) break;
        if (p.module != 0xFFFF && p.offset >= 0x100000000ULL) { elog("patch %u: offset 0x%llx is not an eboot offset - skipped", i, (unsigned long long)p.offset); continue; }
        if (p.off_len > MAX_BYTES) p.off_len = MAX_BYTES;
        if (p.len > MAX_BYTES) p.len = MAX_BYTES;
        g_live[g_live_n].p = p;
        g_live[g_live_n].applied = 0;
        g_live_n++;
    }
    fclose(f);
    memcpy(g_cur_title, h.title_id, 16);
    elog("loaded %d patches for %.16s", g_live_n, h.title_id);
    return 1;
}

int main(int c, char **v) {
  for (int k = 1; k < c; k++) { printf("%s\n", v[k]); if (!load_table(v[k])) { printf("  NOT loaded\n"); continue; }
    for (int i = 0; i < g_live_n; i++) { pct_patch *p = &g_live[i].p; printf("  patch %d: offset 0x%llx len %u on", i, (unsigned long long)p->offset, p->len);
      for (int b = 0; b < p->len; b++) printf(" %02X", p->on[b]); printf("  off"); for (int b = 0; b < p->off_len; b++) printf(" %02X", p->off[b]); printf("\n"); } }
}