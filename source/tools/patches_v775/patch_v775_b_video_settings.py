# v7.75 (b): opzioni video del lettore anche nelle impostazioni (gruppo Video e sub)
# Upscaling (FSR 1), frame generation e "look" (filtri) erano solo nel menu del lettore.
# Sono le stesse variabili, salvate nello stesso file (videofx.txt): cambiarle da una parte
# le cambia anche dall'altra.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# righe nuove (46, 47, 48) in fondo alla tabella dei valori
s = rep(s, '''        int hapt = s.haptics ? 1 : 0;''', '''        int hapt = s.haptics ? 1 : 0;
        int fgen = framegen_on_ ? 1 : 0; // v7.75
        static const char *const kUpscale[] = {"Off", "FSR 1"};
        const char *look_names[psplay::vfx::kLookCount];
        for (int li = 0; li < psplay::vfx::kLookCount; ++li)
            look_names[li] = vfx_look_name(li);''')
s = rep(s, '''            {T("Simultaneous downloads", "Download simultanei"), &dl_parallel_, 1, 6, nullptr}, // v7.40
        };''', '''            {T("Simultaneous downloads", "Download simultanei"), &dl_parallel_, 1, 6, nullptr}, // v7.40
            // v7.75: opzioni video del lettore
            {T("Upscaling", "Upscaling"), &video_fx_, 0, 1, kUpscale},
            {T("Frame generation", "Frame generation"), &fgen, 0, 1, kOnOff},
            {T("Picture look", "Look immagine"), &vlook_, 0, psplay::vfx::kLookCount - 1, look_names},
        };''')
s = rep(s, '''            if (settings_sel_ == 45) // v7.40: download simultanei
                dl_parallel_apply(true);''', '''            if (settings_sel_ == 45) // v7.40: download simultanei
                dl_parallel_apply(true);
            if (settings_sel_ >= 46 && settings_sel_ <= 48) // v7.75: opzioni video
            {
                framegen_on_ = fgen != 0;
                vfx_save();
            }''')
# gruppo Video e sub
s = rep(s, '''            {7, 12, 14, 15, 13, 9, 10, 11, -1},             // video e sub''',
        '''            {7, 12, 14, 46, 47, 48, 15, 13, 9, 10, 11, -1}, // video e sub (v7.75: + 46-48)''')
s = rep(s, '''        static const int k[kSetGroups][11] = {''', '''        static const int k[kSetGroups][13] = {''')
# tabella del disegno
s = rep(s, '''        Row rows[46];''', '''        Row rows[49]; // v7.75: + opzioni video''')
s = rep(s, '''        rows[45] = {T("Simultaneous downloads", "Download simultanei"), ""}; // v7.40
        std::snprintf(rows[45].value, 32, "%d", dl_parallel_);''', '''        rows[45] = {T("Simultaneous downloads", "Download simultanei"), ""}; // v7.40
        std::snprintf(rows[45].value, 32, "%d", dl_parallel_);
        rows[46] = {T("Upscaling", "Upscaling"), ""}; // v7.75
        std::snprintf(rows[46].value, 32, "%s", video_fx_ ? "FSR 1" : "Off");
        rows[47] = {T("Frame generation", "Frame generation"), ""};
        std::snprintf(rows[47].value, 32, "%s", framegen_on_ ? T("On", "Attiva") : T("Off", "Spenta"));
        rows[48] = {T("Picture look", "Look immagine"), ""};
        std::snprintf(rows[48].value, 32, "%s", vfx_look_name(vlook_));''')
s = rep(s, '''        const float row_h = count > 8 ? 70.0f : 82.0f; // v7.3: mai overlap coi tab''',
        '''        // v7.3: mai overlap coi tab; v7.75: fino a 11 righe entro lo schermo (356 + 11 x 58 = 994)
        const float row_h = count > 10 ? 58.0f : count > 8 ? 70.0f : 82.0f;''')
save('src/concepts/psplay.cpp', s)
print('patch_v775_b_video_settings: ok')
