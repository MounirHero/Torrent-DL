# v8.43 (a): the real cause of the browser-check crash, and a guard against the whole family
#  - v8.42 moved the cookie resolve to a worker thread; the crash moved with it (thread
#    "bck_resolve", rip 0x0): it was not the main-thread stack (my v8.42 guess was wrong).
#  - The cookie resolve parses the answer with strcasestr(). In the SDK strcasestr exists only in
#    libScePosixForWebKit, the POSIX module of the browser process, which is not initialised in an
#    app: calling it jumps to an invalid address. Same family as getaddrinfo (v7.16) and statvfs.
#  - strcasestr and fnmatch (the only two such imports; fnmatch is used by libcurl for FTP
#    wildcards) are now defined in ppcore_shims.c, so the app no longer imports them.
#  - tools/check_imports.py runs after every link: the build stops if the app imports a
#    browser-only function or one known to be missing on the console.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/ppcore/ppcore_shims.c')
c += r'''

/* ------------------------------------------------------------------ v8.43
 * strcasestr and fnmatch: in the SDK they exist only in libScePosixForWebKit (browser process,
 * not initialised in an app -> jump to an invalid address, crash of the browser-check resolve).
 * Defined here so the app does not import them. tools/check_imports.py keeps it that way. */
#include <ctype.h>
char *strcasestr(const char *hay, const char *needle)
{
    if (!hay || !needle) return NULL;
    if (!*needle) return (char *)hay;
    const size_t n = strlen(needle);
    for (; *hay; ++hay)
    {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) ++i;
        if (i == n) return (char *)hay;
    }
    return NULL;
}
/* glob match: '*', '?', '[...]' with ranges and '!'/'^'; flag 0x10 (FNM_CASEFOLD) ignores case.
 * Returns 0 on match, 1 (FNM_NOMATCH) otherwise. */
static int pp_fold(int c, int fold) { return fold ? tolower((unsigned char)c) : (unsigned char)c; }
int fnmatch(const char *pat, const char *str, int flags)
{
    const int fold = (flags & 0x10) != 0;
    const char *sp = NULL, *ss = NULL;
    while (*str)
    {
        if (*pat == '*') { sp = ++pat; ss = str; continue; }
        if (*pat == '?') { ++pat; ++str; continue; }
        if (*pat == '[')
        {
            const char *p = pat + 1;
            int neg = 0, ok = 0;
            if (*p == '!' || *p == '^') { neg = 1; ++p; }
            const int c = pp_fold(*str, fold);
            int first = 1;
            while (*p && (first || *p != ']'))
            {
                first = 0;
                int lo = pp_fold(*p, fold), hi = lo;
                if (p[1] == '-' && p[2] && p[2] != ']') { hi = pp_fold(p[2], fold); p += 2; }
                if (c >= lo && c <= hi) ok = 1;
                ++p;
            }
            if (*p == ']' && ok != neg) { pat = p + 1; ++str; continue; }
        }
        else if (*pat && pp_fold(*pat, fold) == pp_fold(*str, fold)) { ++pat; ++str; continue; }
        if (sp) { pat = sp; str = ++ss; continue; }
        return 1;
    }
    while (*pat == '*') ++pat;
    return *pat ? 1 : 0;
}
'''
save('src/ppcore/ppcore_shims.c', c)
shutil.copyfile(os.path.join(HERE, 'check_imports.py'), os.path.join(ROOT, 'tools/check_imports.py'))
b = load('tools/build.sh')
b = rep(b, '''ninja_run

app="$dist/$title_id"''', '''ninja_run
# v8.43: stop if the app imports a function that crashes on the console (browser-only or missing)
python3 "$root/tools/check_imports.py" "$build/llvm-pie.elf" "$sdk_root/target/lib" || exit 1

app="$dist/$title_id"''')
save('tools/build.sh', b)
print('patch_v843_a_posix_shims: ok')
