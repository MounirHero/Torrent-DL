#include <cstddef>
#pragma once
/* PPH minimal external_symbols stub — only what homeui_top_nav_patch.cpp actually calls */
#include "pph_types.h"
#include <cstdint>
typedef void* MonoClass;
typedef void* MonoDomain;
extern MonoDomain *Root_Domain;
static inline void *mono_str_ui(const char *s)
{
    /* Resolved at runtime by pph_mono.cpp; fallback: return nullptr */
    extern void *(*g_mono_string_new)(void *, const char *);
    return g_mono_string_new ? g_mono_string_new(Root_Domain, s) : nullptr;
}
static inline const char *Mono_to_String(void *ms)
{
    extern char *(*g_mono_string_to_utf8)(void *);
    return g_mono_string_to_utf8 ? g_mono_string_to_utf8(ms) : "";
}
static inline int sceKernelMprotect_stub(void *addr, size_t len, int prot)
{
    extern int mprotect(void*, size_t, int);
    return mprotect(addr, len, prot);
}
