# v7.39: emulatori - schermo nero in tutti i sistemi
# I glue scrivono l'immagine gia' ingrandita (scala intera) e centrata in g_emu_screen
# (1920x1080, bordi neri); la pagina di gioco caricava nella texture solo i primi
# "larghezza nativa x altezza nativa" pixel (es. 256x240 per il NES): l'angolo in alto a
# sinistra, cioe' bordo nero. Verificato sul PC con il core NES reale e una ROM di prova:
# angolo 0 pixel accesi, buffer intero 983.040 pixel accesi (immagine 4x centrata).
#  - la pagina carica l'intero buffer 1920x1080 e lo mostra a tutto schermo
#  - glue PS1: mancava il limite di larghezza degli altri glue (512x240 x4 = 2048 px:
#    scrittura oltre il bordo destro del buffer)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        emu_draw_screen(g_emu_screen);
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
            return;''', '''        emu_draw_screen(g_emu_screen);
        int nw = 0, nh = 0;
        emu_get_screen_size(&nw, &nh);
        if (++emu_diag_frames_ == 120) // v7.39: diagnosi schermo nero dopo ~2 s
        {
            long lit = 0;
            for (int i = 0; i < 1920 * 1080; i += 7)
                lit += (g_emu_screen[i] & 0x00ffffffu) != 0;
            PPL_I("emulatori", "dopo 120 fotogrammi: immagine nativa %dx%d, pixel accesi (campione) %ld%s", nw, nh, lit,
                  nw <= 0 || nh <= 0 ? " (il core non ha fornito dimensioni)" : lit == 0 ? " (il core non disegna)" : "");
        }
        if (nw <= 0 || nh <= 0)
            return;
        // v7.39: il glue impagina gia' l'immagine (scala intera, centrata) nell'intero buffer
        // 1920x1080: si carica tutto il buffer (prima solo l'angolo nativo = bordo nero)
        const int w = 1920, h = 1080;''')
s = rep(s, '''        // aspect fit centrato
        const float sa = static_cast<float>(w) / h, va = 1920.0f / 1080.0f;
        Rect dst{0, 0, 1920, 1080};
        if (sa < va)
        {
            dst.w = 1080.0f * sa;
            dst.x = (1920.0f - dst.w) / 2;
        }
        else
        {
            dst.h = 1920.0f / sa;
            dst.y = (1080.0f - dst.h) / 2;
        }
        list.image(emu_tex_, dst, gfx::kFullUv, kWhite, 0.0f);''', '''        const Rect dst{0, 0, 1920, 1080}; // v7.39: il buffer e' gia' 1920x1080 impaginato
        list.image(emu_tex_, dst, gfx::kFullUv, kWhite, 0.0f);''')
save('src/concepts/psplay.cpp', s)

g = load('src/emu/psx2/psx_glue.c')
g = rep(g, '''    int scale = 1080 / (int)height;
    if (scale < 1) scale = 1;
    int draw_w = (int)width  * scale;''', '''    int scale = 1080 / (int)height;
    if ((int)width * scale > 1920) scale = 1920 / (int)width; /* v7.39 (PS Play): come gli altri glue */
    if (scale < 1) scale = 1;
    int draw_w = (int)width  * scale;''')
save('src/emu/psx2/psx_glue.c', g)
print('patch_v739_c_emu_screen: ok')
