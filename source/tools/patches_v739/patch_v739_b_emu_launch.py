# v7.39: emulatori - PS1 .cue/.m3u accettati, esito del caricamento e diagnosi schermo nero
#  - PS1: il controllo voleva file >= 32 KB, ma .cue/.m3u sono piccoli file di testo che
#    rimandano al .bin: "ROM NON VALIDA" per ogni gioco .cue. Ora si controlla il primo file
#    dati indicato (FILE "..."), che deve esistere accanto
#  - log [emulatori] "caricamento OK/FALLITO" per ogni sistema
#  - pagina di gioco: dopo ~2 s il log riporta dimensione dell'immagine e pixel non neri
#    (distingue "il core non disegna" da "l'immagine non arriva allo schermo")
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

p = 'src/emu/emu_core.c'
s = load(p)
s = rep(s, '''static int emu_validate_rom(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;''', '''/* v7.39 (PS Play): .cue/.m3u -> primo file dati indicato (FILE "..." o riga del .m3u) */
static int emu_cue_data_ok(const char *path)
{
    char line[1024], dir[1024], data[2048];
    const char *slash = strrchr(path, '/');
    size_t dl = slash ? (size_t)(slash - path + 1) : 0;
    FILE *f = fopen(path, "rb");
    struct stat st;
    int is_m3u = strlen(path) > 4 && strcasecmp(path + strlen(path) - 4, ".m3u") == 0;
    if (!f) return 0;
    if (dl >= sizeof dir) dl = sizeof dir - 1;
    memcpy(dir, path, dl); dir[dl] = 0;
    while (fgets(line, sizeof line, f)) {
        char *a = line, *b;
        while (*a == ' ' || *a == '\\t') a++;
        if (is_m3u) {
            if (*a == '#' || *a == '\\r' || *a == '\\n' || !*a) continue;
            b = a + strcspn(a, "\\r\\n"); *b = 0;
        } else {
            if (strncasecmp(a, "FILE", 4) != 0) continue;
            a = strchr(a, '"'); if (!a) continue; a++;
            b = strchr(a, '"'); if (!b) continue; *b = 0;
        }
        if (a[0] == '/') snprintf(data, sizeof data, "%s", a);
        else snprintf(data, sizeof data, "%s%s", dir, a);
        fclose(f);
        if (stat(data, &st) != 0) {
            extern void pp_log_write(const char*, const char*, const char*, ...);
            pp_log_write("emulatori", "cue", "file dati mancante: %.200s", data);
            return 0;
        }
        return st.st_size >= 0x8000;
    }
    fclose(f);
    return 0;
}

static int emu_validate_rom(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    if (g_emu_current_sys == EMU_SYS_PS1) {
        size_t n = strlen(path);
        if (n > 4 && (strcasecmp(path + n - 4, ".cue") == 0 || strcasecmp(path + n - 4, ".m3u") == 0))
            return emu_cue_data_ok(path);
    }''')
s = rep(s, '''        ok = (a78_glue_load_game(path) == 0);
#endif
    return ok ? 0 : -1;
}''', '''        ok = (a78_glue_load_game(path) == 0);
#endif
    { extern void pp_log_write(const char*, const char*, const char*, ...);
      pp_log_write("emulatori", __func__, "caricamento %s sys=%d", ok ? "OK" : "FALLITO", (int)g_emu_current_sys); }
    return ok ? 0 : -1;
}''')
if '#include <strings.h>' not in s:
    s = s.replace('#include <string.h>', '#include <string.h>\n#include <strings.h>', 1)
save(p, s)

q = 'src/concepts/psplay.cpp'
s = load(q)
s = rep(s, '''    void draw_emuplay(gfx::DrawList &list) const
    {
        emu_draw_screen(g_emu_screen);
        int w = 0, h = 0;
        emu_get_screen_size(&w, &h);
        if (w <= 0 || h <= 0)
            return;''', '''    void draw_emuplay(gfx::DrawList &list) const
    {
        emu_draw_screen(g_emu_screen);
        int w = 0, h = 0;
        emu_get_screen_size(&w, &h);
        if (++emu_diag_frames_ == 120) // v7.39: diagnosi schermo nero dopo ~2 s
        {
            long lit = 0;
            for (int i = 0; i < w * h && w > 0 && h > 0; ++i)
                lit += (g_emu_screen[i] & 0x00ffffffu) != 0;
            PPL_I("emulatori", "dopo 120 fotogrammi: immagine %dx%d, pixel non neri %ld%s", w, h, lit,
                  w <= 0 || h <= 0 ? " (il core non ha fornito dimensioni)" : lit == 0 ? " (il core non disegna)" : "");
        }
        if (w <= 0 || h <= 0)
            return;''')
s = rep(s, '''    mutable std::uint32_t emu_tex_ = 0;''', '''    mutable std::uint32_t emu_tex_ = 0;
    mutable int emu_diag_frames_ = 0; // v7.39''')
s = rep(s, '''            page_ = Page::emuplay;''', '''            page_ = Page::emuplay;
            emu_diag_frames_ = 0; // v7.39''')
save(q, s)
print('patch_v739_b_emu_launch: ok')
