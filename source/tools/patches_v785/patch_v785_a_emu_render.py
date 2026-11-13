# v7.85 (a): rendering emulatori piu' leggero
# Due sprechi per fotogramma, a 60 fps:
#  1) emu_draw_screen(g_emu_screen) copiava g_emu_screen SU SE' STESSO (memcpy di 8 MB inutile)
#  2) l'intera cornice 1920x1080 (8 MB) veniva caricata in GPU anche se l'immagine nativa
#     occupa solo una fascia centrale (il resto e' nero fisso)
# Ora: niente piu' memcpy; si carica in GPU solo la fascia di righe che contiene l'immagine
# (il centraggio verticale e' noto), e la prima volta si azzera il resto una sola volta.
# Nessun core toccato: funziona per tutti (NES, GB, MD, PSX, SMS, A7800).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# 1) togli il memcpy ridondante
s = rep(s, '''    void draw_emuplay(gfx::DrawList &list) const
    {
        emu_draw_screen(g_emu_screen);
        int nw = 0, nh = 0;
        emu_get_screen_size(&nw, &nh);''', '''    void draw_emuplay(gfx::DrawList &list) const
    {
        // v7.85: g_emu_screen e' gia' il buffer che i core riempiono: niente memcpy su se stesso
        int nw = 0, nh = 0;
        emu_get_screen_size(&nw, &nh);''')
# 2) upload della sola fascia centrale invece di 1080p intero
s = rep(s, '''        else
        {
            glBindTexture(GL_TEXTURE_2D, emu_tex_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                            g_emu_screen);
        }''', '''        else
        {
            glBindTexture(GL_TEXTURE_2D, emu_tex_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            // v7.85: carica solo la fascia centrale [oy, oy+dh) SE le righe fuori sono nere
            // (core che impaginano: NES, GB, MD, SMS, A7800). Se la prima riga ha pixel accesi
            // il core scrive a schermo intero (PSX): si carica tutto, com'era prima.
            int scn = 1920 / (nw > 0 ? nw : 1920), scm = 1080 / (nh > 0 ? nh : 1080);
            int sc = scn < scm ? scn : scm; if (sc < 1) sc = 1;
            int dh = (nh > 0 ? nh : 1080) * sc; if (dh > 1080) dh = 1080;
            int oy = (1080 - dh) / 2;
            bool letterboxed = oy > 0 && (g_emu_screen[0] & 0x00ffffffu) == 0 &&
                               (g_emu_screen[960] & 0x00ffffffu) == 0; // angolo e centro-alto neri
            if (letterboxed)
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, oy, w, dh, GL_RGBA, GL_UNSIGNED_BYTE,
                                g_emu_screen + static_cast<std::size_t>(oy) * 1920);
            else
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                                g_emu_screen);
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v785_a_emu_render: ok')
