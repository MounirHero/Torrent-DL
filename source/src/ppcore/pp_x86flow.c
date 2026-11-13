/* pp_x86flow.c - PS Play v1.005: C port of ps5bp's core/x86flow.py (cherryduck, MIT) on capstone 5.0.9.
 * Kept line for line: canon(), IGNORE, CALLER_SAVED on calls, rip / store / branch target, func_start (int3 x2 or eight
 * zero bytes before), function_at (stop at int3 past va, resync, split at an aligned `push rbp` after ret/jmp/ud2/int3),
 * last_write, def_chain, imm_written, read_before_write, rel32_target. Checked against the Python on real code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pp_x86flow.h"

static csh g_cs; static int g_cs_ok;
int px_init(void)
{
    if (g_cs_ok) return 0;
    if (cs_open(CS_ARCH_X86, CS_MODE_64, &g_cs) != CS_ERR_OK) return -1;
    cs_option(g_cs, CS_OPT_DETAIL, CS_OPT_ON);
    g_cs_ok = 1;
    return 0;
}
csh px_handle(void) { px_init(); return g_cs; }
int px_regs_has(const px_regs *s, const char *r) { for (int i = 0; i < s->n; ++i) if (!strcmp(s->r[i], r)) return 1; return 0; }
static void regs_add(px_regs *s, const char *r) { if (!px_regs_has(s, r) && s->n < 40) { snprintf(s->r[s->n], 8, "%.7s", r); s->n++; } }
static int is_digits(const char *s) { if (!*s) return 0; for (; *s; ++s) if (*s < '0' || *s > '9') return 0; return 1; }
void px_canon(const char *name, char *out)
{
    /* if name.startswith("r") and name[1:3].rstrip("dwb").isdigit(): "r" + digits of name[1:] */
    if (name[0] == 'r') {
        char t[3] = {0}; strncpy(t, name + 1, 2);
        int l = (int)strlen(t);
        while (l > 0 && (t[l - 1] == 'd' || t[l - 1] == 'w' || t[l - 1] == 'b')) t[--l] = 0;
        if (is_digits(t)) { int o = 0; out[o++] = 'r'; for (const char *c = name + 1; *c && o < 7; ++c) if (*c >= '0' && *c <= '9') out[o++] = *c; out[o] = 0; return; }
    }
    char n[16]; strncpy(n, name, 15); n[15] = 0;
    static const char *const two[] = {"ax", "bx", "cx", "dx", "si", "di", "bp", "sp", 0};
    for (int k = 0; k < 2; ++k) {
        const char pre = k ? 'e' : 'r';
        if (n[0] == pre) for (int i = 0; two[i]; ++i) if (!strcmp(n + 1, two[i])) { memmove(n, n + 1, strlen(n)); break; }
    }
    if (!strcmp(n, "ax") || !strcmp(n, "bx") || !strcmp(n, "cx") || !strcmp(n, "dx") ||
        !strcmp(n, "al") || !strcmp(n, "ah") || !strcmp(n, "bl") || !strcmp(n, "bh") ||
        !strcmp(n, "cl") || !strcmp(n, "ch") || !strcmp(n, "dl") || !strcmp(n, "dh")) {
        snprintf(out, 8, "r%cx", n[0]); return;
    }
    static const char *const leg[] = {"si", "sil", "di", "dil", "bp", "bpl", "sp", "spl", 0};
    for (int i = 0; leg[i]; ++i) if (!strcmp(n, leg[i])) { snprintf(out, 8, "r%c%c", n[0], n[1]); return; }
    strncpy(out, name, 7); out[7] = 0;
}
static int ignored(const char *r) { return !strcmp(r, "rsp") || !strcmp(r, "rip") || !strcmp(r, "rflags") || !strcmp(r, "flags") || !strcmp(r, "eflags") || !strcmp(r, "fpsw"); }
static const char *const CALLER_SAVED[] = {"rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", 0};
static void mk(cs_insn *i, px_insn *o)
{
    memset(o, 0, sizeof *o);
    o->address = i->address; o->size = i->size;
    _Static_assert(sizeof o->mnemonic == sizeof i->mnemonic && sizeof o->op_str == sizeof i->op_str, "capstone string sizes");
    memcpy(o->mnemonic, i->mnemonic, sizeof o->mnemonic); memcpy(o->op_str, i->op_str, sizeof o->op_str);
    memcpy(o->bytes, i->bytes, i->size < 16 ? i->size : 16);
    cs_regs r, w; uint8_t nr = 0, nw = 0; char c[8];
    if (cs_regs_access(g_cs, i, r, &nr, w, &nw) == CS_ERR_OK) {
        for (int k = 0; k < nr; ++k) { px_canon(cs_reg_name(g_cs, r[k]), c); if (!ignored(c)) regs_add(&o->reads, c); }
        for (int k = 0; k < nw; ++k) { px_canon(cs_reg_name(g_cs, w[k]), c); if (!ignored(c)) regs_add(&o->writes, c); }
    }
    o->is_call = cs_insn_group(g_cs, i, CS_GRP_CALL);
    o->is_jump = cs_insn_group(g_cs, i, CS_GRP_JUMP);
    if (o->is_call) for (int k = 0; CALLER_SAVED[k]; ++k) regs_add(&o->writes, CALLER_SAVED[k]);
    o->x86 = i->detail->x86;
    for (int k = 0; k < o->x86.op_count; ++k) {
        const cs_x86_op *op = &o->x86.operands[k];
        if (op->type == X86_OP_MEM) {
            if (op->mem.base == X86_REG_RIP) { o->has_rip = 1; o->rip_target = i->address + i->size + (uint64_t)op->mem.disp; }
            if (op->access & CS_AC_WRITE) o->mem_store = 1;
        }
    }
    if (o->mem_store && o->x86.op_count == 2 && o->x86.operands[1].type == X86_OP_REG) px_canon(cs_reg_name(g_cs, o->x86.operands[1].reg), o->store_src);
    if ((o->is_jump || o->is_call) && o->x86.op_count && o->x86.operands[0].type == X86_OP_IMM) { o->has_target = 1; o->target = (uint64_t)o->x86.operands[0].imm; }
    o->disp_offset = o->has_rip ? o->x86.encoding.disp_offset : 0;
    o->imm_offset = o->has_target ? o->x86.encoding.imm_offset : 0;
}
int px_decode(const uint8_t *code, size_t n, uint64_t va, px_insn **out)
{
    *out = NULL;
    if (px_init()) return 0;
    cs_insn *ins = NULL;
    const size_t cnt = cs_disasm(g_cs, code, n, va, 0, &ins);
    if (!cnt) return 0;
    px_insn *o = malloc(sizeof *o * cnt);
    if (o) for (size_t k = 0; k < cnt; ++k) mk(&ins[k], &o[k]);
    cs_free(ins, cnt);
    *out = o;
    return o ? (int)cnt : 0;
}
uint64_t px_func_start(px_read_fn rd, void *ctx, uint64_t va, uint64_t limit)
{
    const uint64_t lo = va > limit ? va - limit : 0, len = va - lo + 1;
    uint8_t *blob = malloc(len); if (!blob) return lo;
    rd(ctx, lo, blob, len);
    static const uint8_t z8[8] = {0};
    for (uint64_t k = len - 1; k > 1; --k) {
        const uint8_t c = blob[k];
        if (c != 0xCC && blob[k - 1] == 0xCC && blob[k - 2] == 0xCC) { free(blob); return lo + k; }
        if (c != 0 && k >= 8 && !memcmp(blob + k - 8, z8, 8)) { free(blob); return lo + k; }
    }
    free(blob);
    return lo;
}
void px_func_free(px_func *f) { free(f->insns); memset(f, 0, sizeof *f); }
int px_index(const px_func *f, uint64_t va) { for (int k = 0; k < f->n; ++k) if (f->insns[k].address == va) return k; return -1; }
int px_function_at(px_read_fn rd, void *ctx, uint64_t va, uint64_t max_size, px_func *f)
{
    memset(f, 0, sizeof *f);
    const uint64_t st = px_func_start(rd, ctx, va, 0x8000);
    const uint64_t len = max_size > va - st + 0x400 ? max_size : va - st + 0x400;
    uint8_t *code = malloc(len); if (!code) return -1;
    rd(ctx, st, code, len);
    px_insn *all = NULL; const int na = px_decode(code, len, st, &all);
    free(code);
    int n = 0;
    for (; n < na; ++n) if (!strcmp(all[n].mnemonic, "int3") && all[n].address > va) break;
    int at = 0, inside = 0;
    for (int k = 0; k < n; ++k) { if (all[k].address == va) at = 1; if (all[k].address < va && va < all[k].address + all[k].size) inside = 1; }
    if (!at && !inside) {   /* decoding desynchronised: restart near va */
        free(all);
        uint8_t buf[0x400]; rd(ctx, va, buf, sizeof buf);
        f->start = va; f->n = px_decode(buf, sizeof buf, va, &f->insns);
        return 0;
    }
    /* split at an aligned `push rbp` following ret / jmp / ud2 / int3 */
    uint64_t s = st, nxt = 0; int has_nxt = 0;
    for (int k = 1; k < n; ++k) {
        const px_insn *i = &all[k], *p = &all[k - 1];
        if (!strcmp(i->mnemonic, "push") && !strcmp(i->op_str, "rbp") && i->address % 16 == 0 &&
            (!strcmp(p->mnemonic, "ret") || !strcmp(p->mnemonic, "jmp") || !strcmp(p->mnemonic, "ud2") || !strcmp(p->mnemonic, "int3"))) {
            if (i->address <= va) { if (i->address > s) s = i->address; }
            else if (!has_nxt || i->address < nxt) { nxt = i->address; has_nxt = 1; }
        }
    }
    px_insn *o = malloc(sizeof *o * (size_t)(n ? n : 1)); int m = 0;
    if (!o) { free(all); return -1; }
    for (int k = 0; k < n; ++k) if (all[k].address >= s && (!has_nxt || all[k].address < nxt)) o[m++] = all[k];
    free(all);
    f->start = s; f->insns = o; f->n = m;
    return 0;
}
int px_last_write(const px_func *f, const char *reg, int before, int after)
{
    for (int k = before - 1; k > after; --k) if (px_regs_has(&f->insns[k].writes, reg)) return k;
    return -1;
}
static int is_movlike(const char *m) { return !strcmp(m, "mov") || !strcmp(m, "movzx") || !strcmp(m, "movsxd") || !strcmp(m, "lea"); }
static void roots_add(px_chain *c, const char *r, const char *kind)
{
    char key[16]; snprintf(key, sizeof key, "%s:%s", r, kind);
    for (int i = 0; i < c->nroots; ++i) if (!strcmp(c->roots[i], key)) return;
    if (c->nroots < 64) strcpy(c->roots[c->nroots++], key);
}
void px_def_chain(const px_func *f, const char *reg, int at, int depth, px_chain *c)
{
    memset(c, 0, sizeof *c);
    struct item { char r[8]; int pos, dep; } todo[512]; int nt = 0;
    struct seen { char r[8]; int pos; } seen[1024]; int ns = 0;
    snprintf(todo[0].r, 8, "%.7s", reg); todo[0].pos = at; todo[0].dep = 0; nt = 1;
    while (nt) {
        const struct item it = todo[--nt];
        int dup = 0; for (int i = 0; i < ns; ++i) if (seen[i].pos == it.pos && !strcmp(seen[i].r, it.r)) { dup = 1; break; }
        if (dup || it.dep > depth) continue;
        if (ns < 1024) { strcpy(seen[ns].r, it.r); seen[ns].pos = it.pos; ns++; }
        const int k = px_last_write(f, it.r, it.pos, -1);
        if (k < 0) { roots_add(c, it.r, "entry"); continue; }
        const px_insn *ins = &f->insns[k];
        if (!strcmp(ins->mnemonic, "call")) { roots_add(c, it.r, "call"); continue; }
        if (c->ndefs < 128) c->defs[c->ndefs++] = k;
        px_regs srcs = ins->reads;
        if (is_movlike(ins->mnemonic)) {   /* reads - {r} */
            px_regs t = {0}; for (int i = 0; i < srcs.n; ++i) if (strcmp(srcs.r[i], it.r)) regs_add(&t, srcs.r[i]);
            srcs = t;
        }
        if ((!strcmp(ins->mnemonic, "xor") || !strcmp(ins->mnemonic, "sub")) && ins->x86.op_count == 2 &&
            ins->x86.operands[0].type == X86_OP_REG && ins->x86.operands[1].type == X86_OP_REG && ins->x86.operands[0].reg == ins->x86.operands[1].reg)
            srcs.n = 0;   /* zeroing idiom */
        int mem = 0; for (int i = 0; i < ins->x86.op_count; ++i) if (ins->x86.operands[i].type == X86_OP_MEM) mem = 1;
        if (mem && strcmp(ins->mnemonic, "lea")) roots_add(c, it.r, "mem");
        for (int i = 0; i < srcs.n && nt < 512; ++i) { strcpy(todo[nt].r, srcs.r[i]); todo[nt].pos = k; todo[nt].dep = it.dep + 1; nt++; }
    }
    /* sorted(set(defs)) */
    for (int i = 1; i < c->ndefs; ++i) for (int j = i; j > 0 && c->defs[j - 1] > c->defs[j]; --j) { int t = c->defs[j]; c->defs[j] = c->defs[j - 1]; c->defs[j - 1] = t; }
    int m = 0; for (int i = 0; i < c->ndefs; ++i) if (!m || c->defs[m - 1] != c->defs[i]) c->defs[m++] = c->defs[i];
    c->ndefs = m;
}
int px_imm_written(const px_func *f, const char *reg, int before, uint64_t *imm)
{
    const int k = px_last_write(f, reg, before, -1);
    if (k < 0) return 0;
    const px_insn *i = &f->insns[k];
    if (!strcmp(i->mnemonic, "mov") && i->x86.op_count == 2 && i->x86.operands[1].type == X86_OP_IMM) { *imm = (uint64_t)i->x86.operands[1].imm; return 1; }
    return 0;
}
static void trim(const char *a, size_t n, char *out) { while (n && *a == ' ') { ++a; --n; } while (n && a[n - 1] == ' ') --n; memcpy(out, a, n); out[n] = 0; }
int px_read_before_write(const px_func *f, const char *reg, int start)
{
    for (int k = start; k < f->n; ++k) {
        const px_insn *ins = &f->insns[k];
        if (px_regs_has(&ins->reads, reg)) {
            int zero = 0;
            if ((!strcmp(ins->mnemonic, "xor") || !strcmp(ins->mnemonic, "sub")) && px_regs_has(&ins->writes, reg)) {
                /* op_str.split(",")[0].strip() == op_str.split(",")[-1].strip() */
                const char *c1 = strchr(ins->op_str, ','), *cl = strrchr(ins->op_str, ',');
                char a[160], b[160];
                trim(ins->op_str, c1 ? (size_t)(c1 - ins->op_str) : strlen(ins->op_str), a);
                trim(cl ? cl + 1 : ins->op_str, strlen(cl ? cl + 1 : ins->op_str), b);
                zero = !strcmp(a, b);
            }
            if (!zero) return k;
        }
        if (px_regs_has(&ins->writes, reg)) return -1;
        if (!strcmp(ins->mnemonic, "call")) for (int i = 0; CALLER_SAVED[i]; ++i) if (!strcmp(reg, CALLER_SAVED[i])) return -1;
        if (!strcmp(ins->mnemonic, "ret")) return -1;
    }
    return -1;
}
int px_rel32_target(px_read_fn rd, void *ctx, uint64_t va, uint64_t *tgt)
{
    uint8_t b[6]; rd(ctx, va, b, 6);
    int32_t d;
    if (b[0] == 0xE8 || b[0] == 0xE9) { memcpy(&d, b + 1, 4); *tgt = va + 5 + (uint64_t)(int64_t)d; return 1; }
    if (b[0] == 0x0F && b[1] >= 0x80 && b[1] <= 0x8F) { memcpy(&d, b + 2, 4); *tgt = va + 6 + (uint64_t)(int64_t)d; return 1; }
    return 0;
}

/* ================================================================ regflow.py */
static const char *const STORE_MN[] = {"mov", "movabs", "movups", "movaps", "movdqu", "movdqa", "vmovups", "vmovaps", "vmovdqu", "vmovdqa", "movq", "vmovq", 0};
static const char *const ZERO_MN[] = {"xor", "sub", "vxorps", "vxorpd", "vpxor", "xorps", "xorpd", "pxor", 0};
static int in_list(const char *s, const char *const *l) { for (int i = 0; l[i]; ++i) if (!strcmp(s, l[i])) return 1; return 0; }
static void vcanon(const char *name, char *out)
{   /* xmm3 / ymm3 / zmm3 -> v3 */
    if ((name[0] == 'x' || name[0] == 'y' || name[0] == 'z') && name[1] == 'm' && name[2] == 'm' && is_digits(name + 3)) { snprintf(out, 8, "v%s", name + 3); return; }
    px_canon(name, out);
}
int px_tok_eq(px_tok a, px_tok b) { return a.ver == b.ver && !strcmp(a.reg, b.reg); }
static int fl_ver(const px_flow *fl, const char *r) { for (int i = 0; i < fl->nv; ++i) if (!strcmp(fl->vreg[i], r)) return fl->vver[i]; return 0; }
static px_tok fl_tok(const px_flow *fl, const char *r) { px_tok t; memset(&t, 0, sizeof t); snprintf(t.reg, sizeof t.reg, "%.7s", r); t.ver = fl_ver(fl, r); return t; }
px_loc px_flow_resolve(const px_flow *fl, const char *reg)
{
    for (int i = 0; i < fl->na; ++i) if (!strcmp(fl->areg[i], reg)) return fl->aloc[i];
    px_loc l; l.base = fl_tok(fl, reg); l.off = 0; return l;
}
static void fl_alias_pop(px_flow *fl, const char *r)
{
    for (int i = 0; i < fl->na; ++i) if (!strcmp(fl->areg[i], r)) { fl->na--; memmove(&fl->areg[i], &fl->areg[i + 1], sizeof fl->areg[0] * (size_t)(fl->na - i)); memmove(&fl->aloc[i], &fl->aloc[i + 1], sizeof fl->aloc[0] * (size_t)(fl->na - i)); return; }
}
static void fl_alias_set(px_flow *fl, const char *r, px_loc l)
{
    for (int i = 0; i < fl->na; ++i) if (!strcmp(fl->areg[i], r)) { fl->aloc[i] = l; return; }
    if (fl->na < 64) { snprintf(fl->areg[fl->na], 8, "%.7s", r); fl->aloc[fl->na++] = l; }
}
static void fl_bump(px_flow *fl, const char *r)
{
    int i = 0; for (; i < fl->nv; ++i) if (!strcmp(fl->vreg[i], r)) break;
    if (i == fl->nv) { if (fl->nv >= 64) return; snprintf(fl->vreg[i], 8, "%.7s", r); fl->vver[i] = 0; fl->nv++; }
    fl->vver[i]++;
    fl_alias_pop(fl, r);
}
static int fl_mem_loc(const px_flow *fl, const cs_x86_op *op, px_loc *out)
{
    if (op->mem.base == X86_REG_INVALID || op->mem.index != X86_REG_INVALID || op->mem.base == X86_REG_RIP) return 0;
    char b[8]; px_canon(cs_reg_name(g_cs, op->mem.base), b);
    *out = px_flow_resolve(fl, b); out->off += op->mem.disp;
    return 1;
}
static void regs_del(px_regs *s, const char *r) { for (int i = 0; i < s->n; ++i) if (!strcmp(s->r[i], r)) { s->n--; memmove(s->r[i], s->r[i + 1], 8 * (size_t)(s->n - i)); return; } }
static void fl_step(px_flow *fl, int k, const px_insn *i)
{
    const cs_x86 *x = &i->x86; const int no = x->op_count; const cs_x86_op *ops = x->operands;
    if (no == 2 && ops[0].type == X86_OP_MEM && in_list(i->mnemonic, STORE_MN)) {
        px_loc loc;
        if (fl_mem_loc(fl, &ops[0], &loc)) {
            if (fl->nstores == fl->cap) { int nc = fl->cap ? fl->cap * 2 : 32; px_store *ns = realloc(fl->stores, sizeof *ns * (size_t)nc); if (!ns) return; fl->stores = ns; fl->cap = nc; }
            px_store *s = &fl->stores[fl->nstores++]; memset(s, 0, sizeof *s);
            s->idx = k; s->insn = i; s->base = loc.base; s->off = loc.off; s->size = ops[0].size;
            if (ops[1].type == X86_OP_IMM) { s->has_imm = 1; s->imm = ops[1].imm; }
            if (ops[1].type == X86_OP_REG) vcanon(cs_reg_name(g_cs, ops[1].reg), s->src);
            s->zero = (s->has_imm && s->imm == 0) || (s->src[0] && px_regs_has(&fl->zero, s->src));
        }
    }
    int has_alias = 0; char adst[8] = ""; px_loc aloc; memset(&aloc, 0, sizeof aloc);
    if (no == 2 && ops[0].type == X86_OP_REG && ops[0].size == 8) {
        px_canon(cs_reg_name(g_cs, ops[0].reg), adst);
        if (!strcmp(i->mnemonic, "lea") && ops[1].type == X86_OP_MEM) { if (fl_mem_loc(fl, &ops[1], &aloc)) has_alias = 1; }
        else if (!strcmp(i->mnemonic, "mov") && ops[1].type == X86_OP_REG && ops[1].size == 8) { char s2[8]; px_canon(cs_reg_name(g_cs, ops[1].reg), s2); aloc = px_flow_resolve(fl, s2); has_alias = 1; }
        else if ((!strcmp(i->mnemonic, "add") || !strcmp(i->mnemonic, "sub")) && ops[1].type == X86_OP_IMM && strcmp(adst, "rsp")) {
            aloc = px_flow_resolve(fl, adst); aloc.off += !strcmp(i->mnemonic, "add") ? ops[1].imm : -ops[1].imm; has_alias = 1;
        }
    }
    char zeroing[8] = "";
    int allreg = no >= 2; for (int q = 0; q < no; ++q) if (ops[q].type != X86_OP_REG) allreg = 0;
    if (in_list(i->mnemonic, ZERO_MN) && allreg && ops[no - 1].reg == ops[no - 2].reg) vcanon(cs_reg_name(g_cs, ops[0].reg), zeroing);
    else if (!strcmp(i->mnemonic, "mov") && no == 2 && ops[0].type == X86_OP_REG && ops[1].type == X86_OP_IMM && ops[1].imm == 0) vcanon(cs_reg_name(g_cs, ops[0].reg), zeroing);
    for (int w = 0; w < i->writes.n; ++w) {
        char v[8]; vcanon(i->writes.r[w], v); regs_del(&fl->zero, v);
        if (!strcmp(i->writes.r[w], "rsp")) continue;
        fl_bump(fl, i->writes.r[w]);
    }
    if (zeroing[0]) regs_add(&fl->zero, zeroing);
    if (!strcmp(i->mnemonic, "push") || !strcmp(i->mnemonic, "pop") || !strcmp(i->mnemonic, "leave")) fl_bump(fl, "rsp");
    else if (no >= 1 && ops[0].type == X86_OP_REG) {
        char r0[8]; px_canon(cs_reg_name(g_cs, ops[0].reg), r0);
        if (!strcmp(r0, "rsp") && (!strcmp(i->mnemonic, "add") || !strcmp(i->mnemonic, "sub") || !strcmp(i->mnemonic, "and") || !strcmp(i->mnemonic, "mov") || !strcmp(i->mnemonic, "lea"))) fl_bump(fl, "rsp");
    }
    if (has_alias) fl_alias_set(fl, adst, aloc);
}
void px_flow_scan(const px_func *f, int upto, px_flow *fl)
{
    memset(fl, 0, sizeof *fl);
    for (int k = 0; k < upto && k < f->n; ++k) fl_step(fl, k, &f->insns[k]);
}
void px_flow_free(px_flow *fl) { free(fl->stores); memset(fl, 0, sizeof *fl); }
