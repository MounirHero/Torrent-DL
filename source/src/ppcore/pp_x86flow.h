/* pp_x86flow.h - PS Play v1.005: x86-64 data-flow helpers over one function, a C port of ps5bp's x86flow.py
 * (cherryduck, MIT) on capstone 5.0.9 (the version ps5bp pins): same register sets, same function bounds. */
#ifndef PP_X86FLOW_H
#define PP_X86FLOW_H
#include <stddef.h>
#include <stdint.h>
#include <capstone/capstone.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { char r[40][8]; int n; } px_regs;               /* a set of canonical register names */
int px_regs_has(const px_regs *s, const char *r);
typedef struct {
    uint64_t address; uint16_t size;
    char mnemonic[32]; char op_str[160]; uint8_t bytes[16];
    px_regs reads, writes;
    int has_target; uint64_t target;                             /* rel branch / call target */
    int has_rip; uint64_t rip_target;                            /* [rip+disp] effective address */
    uint8_t disp_offset, imm_offset;
    int mem_store; char store_src[8];
    cs_x86 x86;                                                  /* the operands (capstone detail) */
    int is_call, is_jump;
} px_insn;
/* read(ctx, va, buf, n): fills n bytes at va (zeros where not mapped) */
typedef void (*px_read_fn)(void *ctx, uint64_t va, uint8_t *buf, uint64_t n);
int px_init(void);
csh px_handle(void);                                             /* the capstone handle (register names) */                                               /* 0 ok (opens capstone once) */
int px_decode(const uint8_t *code, size_t n, uint64_t va, px_insn **out);   /* count; *out malloc'd */
uint64_t px_func_start(px_read_fn rd, void *ctx, uint64_t va, uint64_t limit);
typedef struct { uint64_t start; px_insn *insns; int n; } px_func;
int px_function_at(px_read_fn rd, void *ctx, uint64_t va, uint64_t max_size, px_func *f);   /* 0 ok */
void px_func_free(px_func *f);
int px_index(const px_func *f, uint64_t va);                     /* -1 = KeyError */
int px_last_write(const px_func *f, const char *reg, int before, int after);   /* -1 = None */
/* def_chain: defs = indices (sorted, unique), roots = "reg:kind" strings (kind entry|call|mem) */
typedef struct { int defs[128]; int ndefs; char roots[64][16]; int nroots; } px_chain;
void px_def_chain(const px_func *f, const char *reg, int at, int depth, px_chain *out);
int px_imm_written(const px_func *f, const char *reg, int before, uint64_t *imm);   /* 1 = found */
int px_read_before_write(const px_func *f, const char *reg, int start);              /* -1 = None */
int px_rel32_target(px_read_fn rd, void *ctx, uint64_t va, uint64_t *tgt);           /* 1 = found */
void px_canon(const char *name, char *out);                      /* "ecx" -> "rcx", "r8d" -> "r8" */
/* ---- regflow (ps5bp core/regflow.py): register versions + aliases (lea / mov reg,reg / add|sub imm) and the memory
 * stores of a function prefix, so a call's pointer argument can be matched to the stores that built its request ---- */
typedef struct { char reg[8]; int ver; } px_tok;
typedef struct { px_tok base; int64_t off; } px_loc;
typedef struct { int idx; const px_insn *insn; px_tok base; int64_t off; int size; int has_imm; int64_t imm; char src[8]; int zero; } px_store;
typedef struct {
    char vreg[64][8]; int vver[64]; int nv;                        /* register -> version */
    char areg[64][8]; px_loc aloc[64]; int na;                     /* register -> alias */
    px_store *stores; int nstores, cap;
    px_regs zero;                                                  /* vcanon names known to hold zero */
} px_flow;
void px_flow_scan(const px_func *f, int upto, px_flow *fl);      /* Flow().run(fn.insns, upto) */
px_loc px_flow_resolve(const px_flow *fl, const char *reg);
void px_flow_free(px_flow *fl);
int px_tok_eq(px_tok a, px_tok b);
#ifdef __cplusplus
}
#endif
#endif
