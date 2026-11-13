# v7.86 (b): la notifica di estrazione mostra la percentuale
# Il dato g_fm_progress (0..100) e' aggiornato da pp_arch.c durante l'estrazione, ma la UI
# non lo usava: la notifica diceva solo "in corso". Ora, quando un lavoro e' in corso, la
# barra e il sottotitolo mostrano l'avanzamento.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# dichiarazione del simbolo C e un piccolo wrapper, fuori dalla classe
anchor = 'constexpr const char *kPageNames[] ='
decl = ('extern "C" { extern volatile int g_fm_progress; }\n'
        'static inline int psplay_g_fm_progress() { return g_fm_progress; }\n')
s = s.replace(anchor, decl + '    ' + anchor, 1)
s = rep(s, '''        for (const auto &j : jobs_.snapshot())
        {
            NotifEntry e{T("COPY / EXTRACT", "COPIA / ESTRAZIONE"), j.label,
                         j.state == 2 ? T("completed", "completato") : j.state == -1 ? T("error", "errore") : T("in progress", "in corso"),
                         -1.0f,
                         j.state == 2 ? Color::rgb(0x58d68d) : j.state == -1 ? Color::rgb(0xe74c3c) : Color::rgb(0xf5b041),
                         Page::files};
            e.kind = 4;
            e.removable = (j.state == 2 || j.state == -1); // v7.83
            v.push_back(std::move(e));
        }''', '''        for (const auto &j : jobs_.snapshot())
        {
            const int pc = std::clamp((int)psplay_g_fm_progress(), 0, 100); // v7.86
            char jsub[64];
            if (j.state == 2) std::snprintf(jsub, sizeof(jsub), "%s", T("completed", "completato"));
            else if (j.state == -1) std::snprintf(jsub, sizeof(jsub), "%s", T("error", "errore"));
            else if (pc > 0 && pc < 100) std::snprintf(jsub, sizeof(jsub), "%s  %d%%", T("in progress", "in corso"), pc);
            else std::snprintf(jsub, sizeof(jsub), "%s", T("in progress", "in corso"));
            NotifEntry e{T("COPY / EXTRACT", "COPIA / ESTRAZIONE"), j.label, jsub,
                         j.state == 2 ? 1.0f : (j.state == -1 ? -1.0f : (pc > 0 ? pc / 100.0f : -1.0f)),
                         j.state == 2 ? Color::rgb(0x58d68d) : j.state == -1 ? Color::rgb(0xe74c3c) : Color::rgb(0xf5b041),
                         Page::files};
            e.kind = 4;
            e.removable = (j.state == 2 || j.state == -1); // v7.83
            v.push_back(std::move(e));
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v786_b_extract_percent: ok')
