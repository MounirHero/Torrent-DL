# v7.23: flusso "Risolvi sulla console" nella pagina Download.
# Sulla voce bloccata:
#   Croce     -> sblocco dal telefono (v7.22, invariato)
#   Triangolo -> cattura sulla console: avvia nanoDNS+relay sui domini del link, apre il
#                browser di sistema sulla pagina; l'utente supera Cloudflare/captcha e avvia
#                il download; il relay :80 cattura l'URL completo del file e il download riparte.
# Il pannello mostra l'avviso di impostare il DNS primario della PS5 sull'IP della console
# (serve perche' il browser di sistema usi il nanoDNS in-process).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:70], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')

# include + stato
s = rep(s, '''    int dlres_id_ = 0;                // v7.22: voce in sblocco dal telefono
    std::string dlres_label_;
    float dlres_pub_ = 0.5f;''',
        '''    int dlres_id_ = 0;                // v7.22: voce in sblocco dal telefono
    std::string dlres_label_;
    float dlres_pub_ = 0.5f;
    bool dlcap_on_ = false;           // v7.23: cattura sulla console attiva
    std::string dlcap_host_;          // host mostrato nel pannello
    float dlcap_poll_ = 0.0f;''')

# helper: estrai l'host "registrabile" dall'URL (secondo livello incluso)
s = rep(s, '''    // ---------------- v7.22: risolutore assistito (Cloudflare/captcha) ----------------
    static bool dl_blocked(const pp_dl_info &d)''',
        '''    // ---------------- v7.23: cattura sulla console (browser di sistema + nanoDNS) -------
    static std::string cap_host_of(const std::string &url)
    {
        std::size_t a = url.find("://");
        a = a == std::string::npos ? 0 : a + 3;
        const std::size_t b = url.find_first_of("/:", a);
        return url.substr(a, b == std::string::npos ? std::string::npos : b - a);
    }
    void dlcap_start(const std::string &url, const std::string &dir, const std::string &label)
    {
        const std::string host = cap_host_of(url);
        if (host.empty())
            return;
        const char *domains[1] = {host.c_str()};
        pp_capture_set_target(dir.c_str(), label.c_str());
        const int r = pp_capture_start(domains, 1);
        if (r != 0)
        {
            dl_note_ = "Cattura non avviata (err " + std::to_string(r) + ")";
            PPL_I("capture", "pp_capture_start err=%d host=%s", r, host.c_str());
            return;
        }
        pp_capture_launch_browser(url.c_str());
        dlcap_on_ = true;
        dlcap_host_ = host;
        dlcap_poll_ = 0.0f;
        PPL_I("capture", "cattura avviata su %s, browser di sistema aperto", host.c_str());
    }
    void dlcap_stop()
    {
        if (dlcap_on_)
            pp_capture_stop();
        dlcap_on_ = false;
        dlcap_host_.clear();
    }

    // ---------------- v7.22: risolutore assistito (Cloudflare/captcha) ----------------
    static bool dl_blocked(const pp_dl_info &d)''')

# polling della cattura dentro dlres_tick
s = rep(s, '''        for (const auto &r : ppw::take_resolved())
        {''',
        '''        if (dlcap_on_) // v7.23: polling URL catturato dal browser di sistema
        {
            dlcap_poll_ -= 1.0f / 60.0f;
            if (dlcap_poll_ <= 0.0f)
            {
                dlcap_poll_ = 0.4f;
                if (const char *cap = pp_capture_poll())
                {
                    pp_dl_info info[PP_DL_MAX_ITEMS];
                    const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
                    for (int i = 0; i < n; ++i)
                    {
                        if (info[i].id != dlres_id_ || !dl_blocked(info[i]))
                            continue;
                        std::string dir = info[i].dest;
                        const std::size_t sl = dir.rfind('/');
                        dir = sl == std::string::npos ? std::string(psplay::dp("/data/ps_play/downloads"))
                                                      : dir.substr(0, sl);
                        const std::string label = info[i].label;
                        pp_dl_remove(info[i].id);
                        pp_dl_add_ex(cap, dir.c_str(), nullptr, label.c_str(), "CONSOLE", 0);
                        PPL_I("capture", "URL catturato: '%s' riparte col link diretto", label.c_str());
                        dl_note_ = "Catturato dalla console: " + label;
                        break;
                    }
                    dlcap_stop();
                    dlres_id_ = 0;
                    dl_dirty_ = true;
                    feedback.play(audio::Cue::select, 0.8f);
                }
            }
        }
        for (const auto &r : ppw::take_resolved())
        {''')

# pannello: aggiungi la sezione "oppure sulla console" + avviso DNS
s = rep(s, '''        ui::text(list, context_.fonts.regular, "Il pannello si chiude da solo quando arriva il link  \\xC2\\xB7  "
                 "Cerchio per chiudere", r.x + 50, r.y + r.h - 40, 18, kWhite.with_alpha(0.45f));
    }''',
        '''        if (dlcap_on_)
            ui::text(list, context_.fonts.semibold,
                     "Cattura attiva: supera la verifica nel browser, poi avvia il download.",
                     r.x + 50, r.y + r.h - 96, 20, page_accent_);
        else
            ui::text(list, context_.fonts.regular,
                     "Triangolo: risolvi QUI sulla console (apre il browser di sistema).",
                     r.x + 50, r.y + r.h - 96, 20, kWhite.with_alpha(0.75f));
        ui::text(list, context_.fonts.regular,
                 "Per la cattura: Impostazioni PS5 > Rete > DNS manuale > primario = IP di questa console.",
                 r.x + 50, r.y + r.h - 68, 17, kWhite.with_alpha(0.5f));
        ui::text(list, context_.fonts.regular, "Il pannello si chiude da solo quando arriva il link  \\xC2\\xB7  "
                 "Cerchio per chiudere", r.x + 50, r.y + r.h - 40, 18, kWhite.with_alpha(0.45f));
    }''')

# input nel pannello: Triangolo avvia la cattura sulla console
s = rep(s, '''        if (dlres_id_) // v7.22: pannello di sblocco aperto
        {
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
            {
                dlres_id_ = 0;
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }''',
        '''        if (dlres_id_) // v7.22/v7.23: pannello di sblocco aperto
        {
            if (input.is_pressed(Action::north) && !dlcap_on_) // v7.23: risolvi sulla console
            {
                pp_dl_info info[PP_DL_MAX_ITEMS];
                const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
                for (int i = 0; i < n; ++i)
                    if (info[i].id == dlres_id_ && dl_blocked(info[i]))
                    {
                        std::string dir = info[i].dest;
                        const std::size_t sl = dir.rfind('/');
                        dir = sl == std::string::npos ? std::string(psplay::dp("/data/ps_play/downloads"))
                                                      : dir.substr(0, sl);
                        dlcap_start(info[i].url, dir, info[i].label);
                        break;
                    }
                feedback.play(audio::Cue::modal_open, 0.8f);
                return;
            }
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
            {
                dlcap_stop(); // v7.23
                dlres_id_ = 0;
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }''')

# include dell'header di cattura
s = rep(s, '''#include "ppcore/ppcore_webui_glue.hpp"''',
        '''#include "ppcore/ppcore_webui_glue.hpp"
extern "C" {
#include "ppcore/pp_capture.h"
}''', 1)

for a, b in [('psplay::log::init("PS Play Native GL v7.22");', 'psplay::log::init("PS Play Native GL v7.23");'),
             ('"PS Play Native GL v7.22 avviato, root="', '"PS Play Native GL v7.23 avviato, root="')]:
    s = rep(s, a, b)
save('src/concepts/psplay.cpp', s)

V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.007.022"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.007.022"', '"contentVersion": "01.007.023"'))
print('patch_v723_b_capture_ui: ok')
