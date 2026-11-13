/*
 * v8.61: the C-locale pieces libc++'s locale.cpp needs (pulled in by whisper.cpp: std::regex, streams) that the
 * PS5 libc does not export. PS Play only uses the "C" locale, so:
 *  - the *_l functions call the plain ones (the locale argument is the C locale anyway);
 *  - the message catalog says "no catalog" (libc++ then uses its default strings);
 *  - FreeBSD's rune tables are built here for the C locale (full ASCII classes and case maps), using the SDK's
 *    own structures and prototypes, so any mismatch is a compile error and std::ctype / regex classes stay right.
 */
#define _XLOCALE_INLINE extern
#include <ctype.h>
#include <locale.h>
#include <nl_types.h>
#include <runetype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>
#include <xlocale.h>

static _RuneLocale g_c_runes;
static int g_c_init;
static void c_runes_init(void)
{
    if (g_c_init) return;
    for (int c = 0; c < _CACHED_RUNES; ++c)
    {
        unsigned long f = 0;
        if (c < 128)
        {
            const int up = c >= 'A' && c <= 'Z', lo = c >= 'a' && c <= 'z', dg = c >= '0' && c <= '9';
            const int sp = c == ' ' || (c >= '\t' && c <= '\r'), bl = c == ' ' || c == '\t';
            const int cn = c < 32 || c == 127, pr = c >= 32 && c < 127, gr = c > 32 && c < 127;
            if (up) f |= _CTYPE_U | _CTYPE_A;
            if (lo) f |= _CTYPE_L | _CTYPE_A;
            if (dg) f |= _CTYPE_D | _CTYPE_X;
            if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) f |= _CTYPE_X;
            if (sp) f |= _CTYPE_S;
            if (bl) f |= _CTYPE_B;
            if (cn) f |= _CTYPE_C;
            if (pr) f |= _CTYPE_R | _CTYPE_SW1;
            if (gr) f |= _CTYPE_G;
            if (gr && !up && !lo && !dg) f |= _CTYPE_P;
        }
        g_c_runes.__runetype[c] = f;
        g_c_runes.__maplower[c] = (c >= 'A' && c <= 'Z') ? c + 32 : c;
        g_c_runes.__mapupper[c] = (c >= 'a' && c <= 'z') ? c - 32 : c;
    }
    g_c_init = 1;
}
_RuneLocale *__runes_for_locale(locale_t l, int *mb_sb_limit) /* as declared in xlocale/_ctype.h */
{
    (void)l;
    c_runes_init();
    if (mb_sb_limit) *mb_sb_limit = 128;
    return &g_c_runes;
}
unsigned long ___runetype_l(__ct_rune_t c, locale_t l) { (void)l; c_runes_init(); return c >= 0 && c < _CACHED_RUNES ? g_c_runes.__runetype[c] : 0; }
__ct_rune_t ___toupper_l(__ct_rune_t c, locale_t l) { (void)l; c_runes_init(); return c >= 0 && c < _CACHED_RUNES ? g_c_runes.__mapupper[c] : c; }

long long strtoll_l(const char *s, char **e, int b, locale_t l) { (void)l; return strtoll(s, e, b); }
float strtof_l(const char *s, char **e, locale_t l) { (void)l; return strtof(s, e); }
double strtod_l(const char *s, char **e, locale_t l) { (void)l; return strtod(s, e); }
long double strtold_l(const char *s, char **e, locale_t l) { (void)l; return strtold(s, e); }
int strcoll_l(const char *a, const char *b, locale_t l) { (void)l; return strcoll(a, b); }
size_t strxfrm_l(char *d, const char *s, size_t n, locale_t l) { (void)l; return strxfrm(d, s, n); }
int wcscoll_l(const wchar_t *a, const wchar_t *b, locale_t l) { (void)l; return wcscoll(a, b); }
size_t wcsxfrm_l(wchar_t *d, const wchar_t *s, size_t n, locale_t l) { (void)l; return wcsxfrm(d, s, n); }
int iswctype_l(wint_t c, wctype_t t, locale_t l) { (void)l; return iswctype(c, t); }
size_t mbsrtowcs_l(wchar_t *d, const char **s, size_t n, mbstate_t *ps, locale_t l) { (void)l; return mbsrtowcs(d, s, n, ps); }
size_t strftime_l(char *s, size_t n, const char *f, const struct tm *t, locale_t l) { (void)l; return strftime(s, n, f, t); }
int snprintf_l(char *s, size_t n, locale_t l, const char *f, ...) { (void)l; va_list a; va_start(a, f); int r = vsnprintf(s, n, f, a); va_end(a); return r; }
int asprintf_l(char **s, locale_t l, const char *f, ...) { (void)l; va_list a; va_start(a, f); int r = vasprintf(s, f, a); va_end(a); return r; }
int sscanf_l(const char *s, locale_t l, const char *f, ...) { (void)l; va_list a; va_start(a, f); int r = vsscanf(s, f, a); va_end(a); return r; }

nl_catd catopen(const char *name, int flag) { (void)name; (void)flag; return (nl_catd)-1; }
char *catgets(nl_catd c, int set, int num, const char *s) { (void)c; (void)set; (void)num; return (char *)s; }
int catclose(nl_catd c) { (void)c; return 0; }

/* second wave (found at link time once the first was resolved) */
const _RuneLocale *__getCurrentRuneLocale(void) { c_runes_init(); return &g_c_runes; }
unsigned long ___runetype(__ct_rune_t c) { c_runes_init(); return c >= 0 && c < _CACHED_RUNES ? g_c_runes.__runetype[c] : 0; }
__ct_rune_t ___tolower_l(__ct_rune_t c, locale_t l) { (void)l; c_runes_init(); return c >= 0 && c < _CACHED_RUNES ? g_c_runes.__maplower[c] : c; }
int ___mb_cur_max_l(locale_t l) { (void)l; return 1; } /* C locale: one byte per character */
wint_t btowc_l(int c, locale_t l) { (void)l; return btowc(c); }
int wctob_l(wint_t c, locale_t l) { (void)l; return wctob(c); }
struct lconv *localeconv_l(locale_t l) { (void)l; return localeconv(); }
size_t mbrlen_l(const char *__restrict s, size_t n, mbstate_t *__restrict ps, locale_t l) { (void)l; return mbrlen(s, n, ps); }
size_t mbrtowc_l(wchar_t *__restrict d, const char *__restrict s, size_t n, mbstate_t *__restrict ps, locale_t l) { (void)l; return mbrtowc(d, s, n, ps); }
int mbtowc_l(wchar_t *__restrict d, const char *__restrict s, size_t n, locale_t l) { (void)l; return mbtowc(d, s, n); }
size_t wcrtomb_l(char *__restrict d, wchar_t c, mbstate_t *__restrict ps, locale_t l) { (void)l; return wcrtomb(d, c, ps); }
size_t mbsnrtowcs_l(wchar_t *__restrict d, const char **__restrict s, size_t nms, size_t n, mbstate_t *__restrict ps, locale_t l) { (void)l; return mbsnrtowcs(d, s, nms, n, ps); }
size_t wcsnrtombs_l(char *__restrict d, const wchar_t **__restrict s, size_t nwc, size_t n, mbstate_t *__restrict ps, locale_t l) { (void)l; return wcsnrtombs(d, s, nwc, n, ps); }
unsigned long long strtoull_l(const char *s, char **e, int b, locale_t l) { (void)l; return strtoull(s, e, b); }

/* ggml_print_backtrace() tries to start gdb after a crash: nothing to start on the console */
#include <errno.h>
int execlp(const char *file, const char *arg, ...) { (void)file; (void)arg; errno = ENOSYS; return -1; }

/* third wave: the PS5 libc lacks mbsnrtowcs / wcsnrtombs themselves (PC-tested against glibc: 7 cases, 0 differences) */
/* POSIX mbsnrtowcs / wcsnrtombs on top of mbrtowc / wcrtomb (the PS5 libc has the latter, not the former) */
size_t mbsnrtowcs(wchar_t *__restrict dst, const char **__restrict src, size_t nms, size_t len, mbstate_t *__restrict ps)
{
    static mbstate_t own;
    if (!ps) ps = &own;
    const char *s = *src;
    size_t n = 0;
    while (nms > 0 && (!dst || n < len))
    {
        wchar_t wc;
        const size_t r = mbrtowc(&wc, s, nms, ps);
        if (r == (size_t)-1) { if (dst) *src = s; return (size_t)-1; }
        if (r == (size_t)-2) break;                                   /* incomplete character at the end */
        if (r == 0) { if (dst) { dst[n] = 0; *src = NULL; } return n; } /* reached the terminator */
        if (dst) dst[n] = wc;
        s += r; nms -= r; ++n;
    }
    if (dst) *src = s;
    return n;
}
size_t wcsnrtombs(char *__restrict dst, const wchar_t **__restrict src, size_t nwc, size_t len, mbstate_t *__restrict ps)
{
    static mbstate_t own;
    if (!ps) ps = &own;
    const wchar_t *s = *src;
    size_t n = 0;
    char buf[16];
    while (nwc > 0)
    {
        const size_t r = wcrtomb(buf, *s, ps);
        if (r == (size_t)-1) { if (dst) *src = s; return (size_t)-1; }
        if (dst && n + r > len) break;                                /* no room for the whole character */
        if (dst) memcpy(dst + n, buf, r);
        if (*s == 0) { if (dst) *src = NULL; return n + r - 1; }       /* the count excludes the terminator */
        n += r; ++s; --nwc;
    }
    if (dst) *src = s;
    return n;
}

/* fourth wave: std::filesystem in libc++ (used by ggml's backend search, which PS Play disables) references
 * statvfs - the import that crashed the Shop in v8.32 - and fchmodat, link, pathconf, readlink, which only
 * libkernel_sys exports (the module guard keeps it out of the start-up modules). Defined here as "not supported":
 * no import at all, and a clean error if anything ever called them. */
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
int statvfs(const char *__restrict p, struct statvfs *__restrict b) { (void)p; (void)b; errno = ENOSYS; return -1; }
int fchmodat(int fd, const char *p, mode_t m, int f) { (void)fd; (void)p; (void)m; (void)f; errno = ENOSYS; return -1; }
int link(const char *a, const char *b) { (void)a; (void)b; errno = ENOSYS; return -1; }
long pathconf(const char *p, int n) { (void)p; (void)n; errno = ENOSYS; return -1; }
ssize_t readlink(const char *__restrict p, char *__restrict b, size_t n) { (void)p; (void)b; (void)n; errno = EINVAL; return -1; }
