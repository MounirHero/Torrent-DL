# v9.14 (a): browser font error still there on the console with v9.13, whose log proved my v9.08/v9.13 theory WRONG:
#  on the console stat/opendir/access on /app0/assets/browser/res all work. So: no more guessing. Before NetSurf
#  starts, PS Play runs NetSurf's OWN startup steps (linked from libnetsurf_fb / libfreetype / zlib) and logs each
#  result: path list (filepath_path_to_strvec), resource folders (filepath_generate), Messages and DejaVuSans.ttf
#  (filepath_find), opening Messages (gzopen/gzread, as utils/messages.c) and the font (FT_Init_FreeType/FT_New_Face).
#  The first step that fails is the cause. NetSurf also runs with -v (its own detailed log into netsurf.log).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
save('src/psplay/ns_probe.hpp', '''#pragma once
// v9.14: NetSurf's own startup steps, run from PS Play with every result logged (browser font error on the console)
#include <zlib.h>
#include <cerrno>
#include <cstdlib>
#include "psplay/plog.hpp"

extern "C" {
char **filepath_path_to_strvec(const char *path);
char **filepath_generate(char *const *pathv, const char *const *langv);
char *filepath_find(char **respathv, const char *filename);
void filepath_free_strvec(char **pathv);
struct FT_LibraryRec_;
struct FT_FaceRec_;
int FT_Init_FreeType(FT_LibraryRec_ **alibrary);
int FT_New_Face(FT_LibraryRec_ *library, const char *filepathname, long face_index, FT_FaceRec_ **aface);
int FT_Done_Face(FT_FaceRec_ *face);
int FT_Done_FreeType(FT_LibraryRec_ *library);
}

namespace psplay
{
inline void ns_probe(const char *respath)
{
    char **pathv = filepath_path_to_strvec(respath);
    int n = 0;
    for (; pathv && pathv[n]; ++n)
        PPL_I("browser", "probe 1 path[%d] = %s", n, pathv[n]);
    if (n == 0)
        PPL_I("browser", "probe 1 FAIL: filepath_path_to_strvec gave no paths");
    const char *langv[] = {"en", "C", nullptr};
    char **rp = pathv ? filepath_generate(pathv, langv) : nullptr;
    int m = 0;
    for (; rp && rp[m]; ++m)
        PPL_I("browser", "probe 2 respath[%d] = %s", m, rp[m]);
    if (m == 0)
        PPL_I("browser", "probe 2 FAIL: filepath_generate kept no folder");
    char *msg = rp ? filepath_find(rp, "Messages") : nullptr;
    char *font = rp ? filepath_find(rp, "DejaVuSans.ttf") : nullptr;
    PPL_I("browser", "probe 3 Messages -> %s", msg ? msg : "NOT FOUND");
    PPL_I("browser", "probe 3 DejaVuSans.ttf -> %s", font ? font : "NOT FOUND");
    if (msg)
    {
        errno = 0;
        gzFile g = gzopen(msg, "r");
        const int ge = errno;
        char b[256];
        const int r = g ? gzread(g, b, sizeof b) : -1;
        PPL_I("browser", "probe 4 gzopen Messages %s (errno %d), gzread %d B", g ? "ok" : "FAIL", ge, r);
        if (g)
            gzclose(g);
    }
    if (font)
    {
        FT_LibraryRec_ *lib = nullptr;
        FT_FaceRec_ *face = nullptr;
        const int e1 = FT_Init_FreeType(&lib);
        errno = 0;
        const int e2 = e1 == 0 ? FT_New_Face(lib, font, 0, &face) : -1;
        PPL_I("browser", "probe 5 FreeType init %d, FT_New_Face %d (0 = ok, errno %d)", e1, e2, errno);
        if (face)
            FT_Done_Face(face);
        if (lib)
            FT_Done_FreeType(lib);
    }
    std::free(msg);
    std::free(font);
    if (rp)
        filepath_free_strvec(rp);
    if (pathv)
        filepath_free_strvec(pathv);
}
} // namespace psplay
''')
p = load('src/concepts/psplay.cpp')
p = rep(p, '''    static void *ns_thread_main(void *)
    {''', '''    static void *ns_thread_main(void *)
    { // v9.14: -v = NetSurf's detailed log into netsurf.log''')
p = rep(p, '''        static char a0[] = "nsfb", a1[] = "-f", a2[] = "psplay", a3[] = "-w", a4[] = "1280", a5[] = "-h", a6[] = "720";
        char *argv[] = {a0, a1, a2, a3, a4, a5, a6, nullptr};''', '''        static char a0[] = "nsfb", a1[] = "-f", a2[] = "psplay", a3[] = "-w", a4[] = "1280", a5[] = "-h", a6[] = "720",
                    a7[] = "-v";
        char *argv[] = {a0, a1, a2, a3, a4, a5, a6, a7, nullptr};''')
p = rep(p, '''        ns_stage_assets(); // v9.13
        netsurf_fb_main(7, argv);''', '''        ns_stage_assets(); // v9.13
        psplay::ns_probe("/data/ps_play/browser/res:/app0/assets/browser/res:/data/ps_play/browser/fonts:"
                         "/app0/assets/browser/fonts"); // v9.14: NetSurf's own steps, each result logged
        netsurf_fb_main(8, argv);''')
inc = '#include "psplay/plog.hpp"\n'
assert p.count(inc) >= 1
p = p.replace(inc, inc + '#include "psplay/ns_probe.hpp" // v9.14\n', 1)
save('src/concepts/psplay.cpp', p)
print('patch_v914_a_ns_probe: ok')
