/* new_dynarec.h - Stub for x86_64 (no dynarec) */
#ifndef NEW_DYNAREC_H
#define NEW_DYNAREC_H

/* No dynarec on x86_64 for this build */
#define NEW_DYNAREC_NONE 1

static inline void new_dynarec_init(void) {}
static inline void new_dynarec_cleanup(void) {}
static inline void new_dynarec_reset(void) {}
static inline void new_dynarec_recompile_block(void) {}

#endif
