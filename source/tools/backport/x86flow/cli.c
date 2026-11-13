#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pp_x86flow.h"
static unsigned char *img; static size_t ilen; static uint64_t base;
static void rd(void *c, uint64_t va, uint8_t *buf, uint64_t n) { (void)c; memset(buf, 0, n); for (uint64_t k = 0; k < n; ++k) { uint64_t o = va + k - base; if (va + k >= base && o < ilen) buf[k] = img[o]; } }
static void regs(const px_regs *s, char *out) { char t[40][8]; int n = s->n; memcpy(t, s->r, sizeof t); for (int i = 1; i < n; ++i) for (int j = i; j > 0 && strcmp(t[j-1], t[j]) > 0; --j) { char x[8]; memcpy(x, t[j], 8); memcpy(t[j], t[j-1], 8); memcpy(t[j-1], x, 8); } out[0] = 0; for (int i = 0; i < n; ++i) { if (i) strcat(out, ","); strcat(out, t[i]); } }
static void fmt(const px_insn *i) {
    char r[400], w[400], hex[40] = ""; regs(&i->reads, r); regs(&i->writes, w);
    for (int k = 0; k < i->size && k < 16; ++k) sprintf(hex + 2 * k, "%02x", i->bytes[k]);
    char t[24] = "-", rp[24] = "-"; if (i->has_target) sprintf(t, "%llx", (unsigned long long)i->target); if (i->has_rip) sprintf(rp, "%llx", (unsigned long long)i->rip_target);
    printf("%llx %d %s|%s|%s r=%s w=%s t=%s rip=%s d=%d m=%d st=%d src=%s\n", (unsigned long long)i->address, i->size, i->mnemonic, i->op_str, hex, r, w, t, rp, i->disp_offset, i->imm_offset, i->mem_store, i->store_src);
}
int main(int c, char **v) {
    FILE *f = fopen(v[1], "rb"); fseek(f, 0, 2); ilen = (size_t)ftell(f); fseek(f, 0, 0); img = malloc(ilen); fread(img, 1, ilen, f); fclose(f);
    f = fopen(v[2], "r"); fscanf(f, "%llx", (unsigned long long *)&base); fclose(f);
    if (!strcmp(v[3], "decode")) { px_insn *in; int n = px_decode(img, ilen, base, &in); for (int k = 0; k < n; ++k) fmt(&in[k]); return 0; }
    f = fopen(v[4], "r"); unsigned long long va;
    static const char *R[] = {"rdi", "rsi", "rdx", "rcx", "rax", "r8"};
    while (fscanf(f, "%llx", &va) == 1) {
        px_func fn; px_function_at(rd, NULL, va, 0x6000, &fn);
        unsigned long long sum = 0; for (int k = 0; k < fn.n; ++k) sum += fn.insns[k].address;
        const int k = px_index(&fn, va);
        printf("F %llx start=%llx n=%d sum=%llx k=%d\n", va, (unsigned long long)fn.start, fn.n, sum & 0xffffffffffffULL, k);
        if (k >= 0 && !strcmp(v[3], "flow")) for (int q = 0; q < 6; ++q) {
            const int lw = px_last_write(&fn, R[q], k, -1); uint64_t imm; const int hi = px_imm_written(&fn, R[q], k, &imm); const int rb = px_read_before_write(&fn, R[q], k);
            px_chain ch; px_def_chain(&fn, R[q], k, 8, &ch);
            char lws[16] = "None", rbs[16] = "None", ims[24] = "-", defs[2000] = "", roots[1200] = "";
            if (lw >= 0) sprintf(lws, "%d", lw); if (rb >= 0) sprintf(rbs, "%d", rb); if (hi) sprintf(ims, "%llx", (unsigned long long)imm);
            for (int i = 0; i < ch.ndefs; ++i) sprintf(defs + strlen(defs), "%s%d", i ? "," : "", ch.defs[i]);
            for (int i = 1; i < ch.nroots; ++i) for (int j = i; j > 0 && strcmp(ch.roots[j-1], ch.roots[j]) > 0; --j) { char x[16]; memcpy(x, ch.roots[j], 16); memcpy(ch.roots[j], ch.roots[j-1], 16); memcpy(ch.roots[j-1], x, 16); }
            for (int i = 0; i < ch.nroots; ++i) sprintf(roots + strlen(roots), "%s%s", i ? "," : "", ch.roots[i]);
            printf("  %s lw=%s imm=%s rbw=%s defs=%s roots=%s\n", R[q], lws, ims, rbs, defs, roots);
        }
        px_func_free(&fn);
    }
    return 0;
}
