#ifndef CTYPE_FIX_H
#define CTYPE_FIX_H

/*
 * Fix per _ThreadRuneLocale / _DefaultRuneLocale su PS5.
 *
 * IMPORTANTE: <ctype.h> va incluso PRIMA di ridefinire i nomi, altrimenti
 * (a) le macro della libc vincono se l'header viene incluso dopo, e
 * (b) la dichiarazione "int isspace(int);" della libc diventa
 *     "int pp_isspace(int);" e va in conflitto con la static inline qui sotto.
 */
#include <ctype.h>

static inline int pp_tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static inline int pp_toupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
static inline int pp_isalpha(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static inline int pp_isdigit(int c) { return c >= '0' && c <= '9'; }
static inline int pp_isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static inline int pp_isalnum(int c) { return pp_isalpha(c) || pp_isdigit(c); }
static inline int pp_isupper(int c) { return c >= 'A' && c <= 'Z'; }
static inline int pp_islower(int c) { return c >= 'a' && c <= 'z'; }
static inline int pp_isxdigit(int c) { return pp_isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static inline int pp_ispunct(int c) { return c > 32 && c < 127 && !pp_isalnum(c); }

#undef tolower
#undef toupper
#undef isalpha
#undef isdigit
#undef isspace
#undef isalnum
#undef isupper
#undef islower
#undef isxdigit
#undef ispunct

#define tolower  pp_tolower
#define toupper  pp_toupper
#define isalpha  pp_isalpha
#define isdigit  pp_isdigit
#define isspace  pp_isspace
#define isalnum  pp_isalnum
#define isupper  pp_isupper
#define islower  pp_islower
#define isxdigit pp_isxdigit
#define ispunct  pp_ispunct

#endif
