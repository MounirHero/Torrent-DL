# v7.95 (a): FSR/upscaling e frame generation piu' potenti
#  - "Intensità upscaling" (Soft / Normale / Nitido / Ultra): regola la nitidezza RCAS del FSR.
#    Ultra spinge la nitidezza al massimo (sharp_stops 0) per un'immagine piu' incisa.
#  - frame generation a qualita' piu' alta: la miscela usa una curva morbida (ease) invece
#    della sola interpolazione lineare, cosi' il fotogramma generato e' meno "fantasma".
#  - entrambe salvate in videofx.txt (esteso), retrocompatibile.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# stato: livello di nitidezza (0..3)
s = rep(s, '''    int video_fx_ = 1; // v7.31: 1 = upscaling FSR 1 attivo (predefinito), 0 = spento''',
        '''    int video_fx_ = 1; // v7.31: 1 = upscaling FSR 1 attivo (predefinito), 0 = spento
    int fsr_sharp_ = 2; // v7.95: 0 Soft, 1 Normale, 2 Nitido, 3 Ultra''')
# usa il livello scelto nell'upscale (sharp_stops: 0 = massimo)
s = rep(s, '''                shown = vfx_.upscale(shown, vw, vh, pw, ph, 0.4f);''',
        '''                static const float kStops[] = {0.8f, 0.4f, 0.15f, 0.0f}; // Soft..Ultra
                shown = vfx_.upscale(shown, vw, vh, pw, ph, kStops[std::clamp(fsr_sharp_, 0, 3)]);''')
# carica/salva: estendi videofx.txt a 4 valori (compatibile: il 4o puo' mancare)
s = rep(s, '''            int a = 0, b = 0, c = 0;
            if (std::fscanf(f, "%d %d %d", &a, &b, &c) == 3)
            {
                video_fx_ = std::clamp(a, 0, 1);''',
        '''            int a = 0, b = 0, c = 0, d = 2;
            if (std::fscanf(f, "%d %d %d %d", &a, &b, &c, &d) >= 3)
            {
                video_fx_ = std::clamp(a, 0, 1);
                fsr_sharp_ = std::clamp(d, 0, 3);''')
s = rep(s, '''            std::fprintf(f, "%d %d %d\\n", video_fx_, vlook_, framegen_on_ ? 1 : 0);''',
        '''            std::fprintf(f, "%d %d %d %d\\n", video_fx_, vlook_, framegen_on_ ? 1 : 0, fsr_sharp_);''')
# frame generation: curva morbida nella miscela
s = rep(s, '''                if (bt > 0.0f && bt < 1.0f)
                    shown = vfx_.interpolate(fg_prev_, video_tex_, vw, vh, bt);''',
        '''                if (bt > 0.0f && bt < 1.0f)
                {
                    const float be = bt * bt * (3.0f - 2.0f * bt); // v7.95: smoothstep, meno ghosting
                    shown = vfx_.interpolate(fg_prev_, video_tex_, vw, vh, be);
                }''')
# opzione nelle impostazioni video (gruppo Video e sub)
s = rep(s, '''            {T("Upscaling", "Upscaling"), &video_fx_, 0, 1, kUpscale},''',
        '''            {T("Upscaling", "Upscaling"), &video_fx_, 0, 1, kUpscale},
            {T("Upscaling strength", "Intensità upscaling"), &fsr_sharp_, 0, 3, nullptr}, // v7.95''')
save('src/concepts/psplay.cpp', s)
print('patch_v795_a_fsr: ok')
