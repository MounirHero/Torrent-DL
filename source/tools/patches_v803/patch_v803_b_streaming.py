# v8.03 (b): Streaming - icone 3D animate e login con QR
# Icone 3D: ogni servizio ha un'icona "a mattonella" con spessore (estrusione), ombra, luce
# dall'alto e un riflesso che scorre; galleggia piano, quella selezionata si solleva e si
# ingrandisce. Rispetta "Riduci movimento". Icone caricate in modo asincrono (prima sincrono).
# Login con QR (Triangolo sul servizio):
#  - Nuvio: login ufficiale Stremio via link.stremio.com (lo stesso delle TV). Scansioni, accedi
#    dal telefono, e gli addon del tuo account Stremio vengono aggiunti a stremio.cfg.
#  - Jellyfin/Emby/Xtream/Kodi: il QR apre /svc nella WebUI; indirizzo, utente e password
#    finiscono in services.cfg e precompilano il modulo di accesso del servizio.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

# ---- stato + logica del login QR (prima di load_services) ----
s = rep(s, '    void load_services()\n', r'''    // v8.03: login con QR dei servizi
    bool svcqr_open_ = false;
    std::string svcqr_kind_, svcqr_name_;
    std::mutex svcqr_mx_;
    std::string svcqr_code_, svcqr_link_, svcqr_status_;
    std::atomic<int> svcqr_gen_{0}, svcqr_state_{0}; // 0 attesa codice, 1 QR pronto, 2 fatto, -1 errore
    static std::string json_str(const std::string &b, const char *key, std::size_t from = 0)
    {
        const std::string k = std::string("\"") + key + "\":\"";
        const std::size_t a = b.find(k, from);
        if (a == std::string::npos) return "";
        const std::size_t c = b.find('"', a + k.size());
        return c == std::string::npos ? "" : b.substr(a + k.size(), c - a - k.size());
    }
    void svcqr_set(int state, const std::string &status)
    {
        std::lock_guard<std::mutex> lk(svcqr_mx_);
        svcqr_status_ = status;
        svcqr_state_.store(state);
    }
    void svcqr_start(const Service &sv, app::Feedback &feedback)
    {
        svcqr_open_ = true;
        svcqr_kind_ = sv.kind;
        svcqr_name_ = sv.name;
        const int gen = ++svcqr_gen_;
        {
            std::lock_guard<std::mutex> lk(svcqr_mx_);
            svcqr_code_.clear(); svcqr_link_.clear(); svcqr_status_.clear();
        }
        feedback.play(audio::Cue::modal_open, 0.85f);
        if (svcqr_kind_ != "nuvio")
        {
            // media server: pagina /svc della WebUI, preselezionata sul servizio
            std::lock_guard<std::mutex> lk(svcqr_mx_);
            svcqr_link_ = webpanel_.url() + "/svc#" + svcqr_kind_;
            svcqr_status_ = T("Scan with your phone and enter the server details",
                              "Scansiona col telefono e inserisci i dati del server");
            svcqr_state_.store(1);
            return;
        }
        // Nuvio: login Stremio via link.stremio.com
        svcqr_state_.store(0);
        svcqr_status_ = T("Getting a sign-in code...", "Richiesta del codice di accesso...");
        std::thread([this, gen] {
            std::string body;
            if (psplay::http_get("https://link.stremio.com/api/create?type=Create", body, 64 << 10) != 200)
            { if (gen == svcqr_gen_) svcqr_set(-1, T("Stremio not reachable", "Stremio non raggiungibile")); return; }
            const std::string code = json_str(body, "code"), link = json_str(body, "link");
            if (code.empty())
            { if (gen == svcqr_gen_) svcqr_set(-1, T("No code from Stremio", "Nessun codice da Stremio")); return; }
            {
                std::lock_guard<std::mutex> lk(svcqr_mx_);
                if (gen != svcqr_gen_) return;
                svcqr_code_ = code;
                svcqr_link_ = link.empty() ? "https://link.stremio.com?code=" + code : link;
                svcqr_status_ = T("Scan, sign in to Stremio on your phone and confirm",
                                  "Scansiona, accedi a Stremio dal telefono e conferma");
                svcqr_state_.store(1);
            }
            PPL_I("svcqr", "codice Stremio pronto");
            std::string key;
            for (int i = 0; i < 100 && gen == svcqr_gen_ && key.empty(); ++i) // ~5 minuti
            {
                std::this_thread::sleep_for(std::chrono::seconds(3));
                std::string rb;
                if (psplay::http_get("https://link.stremio.com/api/read?type=Read&code=" + code, rb, 64 << 10) == 200)
                    key = json_str(rb, "authKey");
            }
            if (gen != svcqr_gen_) return;
            if (key.empty()) { svcqr_set(-1, T("Timed out: try again", "Tempo scaduto: riprova")); return; }
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/stremio_auth.txt"), "wb"))
            { std::fprintf(f, "%s\n", key.c_str()); std::fclose(f); }
            // addon dell'account -> stremio.cfg (senza doppioni)
            std::string ab;
            const std::string pl = "{\"type\":\"AddonCollectionGet\",\"authKey\":\"" + key + "\",\"update\":true}";
            int added = 0;
            if (psplay::http_post("https://api.strem.io/api/addonCollectionGet", "application/json", pl, ab) == 200)
            {
                std::vector<std::string> have;
                const char *cfg = psplay::dp("/data/ps_play/stremio.cfg");
                if (FILE *f = std::fopen(cfg, "rb"))
                {
                    char line[1024];
                    while (std::fgets(line, sizeof(line), f)) { line[std::strcspn(line, "\r\n")] = 0; have.push_back(line); }
                    std::fclose(f);
                }
                std::size_t at = 0;
                while (true)
                {
                    std::string u = json_str(ab, "transportUrl", at);
                    if (u.empty()) break;
                    at = ab.find("\"transportUrl\":\"", at) + 16;
                    const std::size_t mj = u.rfind("/manifest.json");
                    if (mj != std::string::npos) u = u.substr(0, mj);
                    if (std::find(have.begin(), have.end(), u) == have.end()) { have.push_back(u); ++added; }
                }
                if (FILE *f = std::fopen(cfg, "wb"))
                { for (const auto &l : have) std::fprintf(f, "%s\n", l.c_str()); std::fclose(f); }
            }
            char msg[160];
            std::snprintf(msg, sizeof(msg), "%s %d", T("Signed in. Addons imported:", "Accesso fatto. Addon importati:"), added);
            svcqr_set(2, msg);
            PPL_I("svcqr", "login Stremio riuscito, addon nuovi: %d", added);
        }).detach();
    }
    void svcqr_close(app::Feedback &feedback)
    {
        ++svcqr_gen_; // ferma il thread di attesa
        svcqr_open_ = false;
        load_services(); // rilegge services.cfg (indirizzi inseriti dal telefono)
        feedback.play(audio::Cue::modal_close, 0.8f);
    }
    void draw_svcqr(gfx::DrawList &list) const
    {
        if (!svcqr_open_) return;
        const ui::Fonts &fonts = context_.fonts;
        std::string code, link, status;
        {
            std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(svcqr_mx_));
            code = svcqr_code_; link = svcqr_link_; status = svcqr_status_;
        }
        const int st = svcqr_state_.load();
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.82f));
        const Rect card{560, 170, 800, 740};
        list.shadow({card.x, card.y + 14, card.w, card.h}, 32, 40, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(card, 32, Color::rgb(0x111318, 0.98f));
        std::string title = std::string(T("Sign in to ", "Accedi a ")) + svcqr_name_;
        ui::text(list, fonts.display, title.c_str(), card.cx(), card.y + 76, 40, kWhite, gfx::Align::center);
        if (st >= 1 && !link.empty() && st != 2)
        {
            list.rounded_rect({card.cx() - 170, card.y + 120, 340, 340}, 20, kWhite);
            draw_qr_small(list, link, card.cx() - 150, card.y + 140, 300);
        }
        else if (st == 2)
        {
            list.circle(card.cx(), card.y + 290, 90, Color::rgb(0x2ecc71, 0.2f));
            ui::text(list, fonts.display, "\xE2\x9C\x93", card.cx(), card.y + 322, 96, Color::rgb(0x2ecc71), gfx::Align::center);
        }
        else
        {
            const int dots = static_cast<int>(clock_ * 3.0) % 4;
            ui::text(list, fonts.display, std::string(static_cast<std::size_t>(dots), '.').c_str(),
                     card.cx(), card.y + 300, 80, kWhite.with_alpha(0.5f), gfx::Align::center);
        }
        if (!code.empty() && st == 1)
            ui::text(list, fonts.display, code.c_str(), card.cx(), card.y + 530, 52, page_accent_, gfx::Align::center, 6.0f);
        ui::paragraph(list, fonts.regular, status.c_str(), card.x + 60, card.y + (code.empty() ? 540 : 590), 22,
                      card.w - 120, 30, st < 0 ? Color::rgb(0xff8a80) : kWhite.with_alpha(0.7f), 2);
        draw_hint_line(list, fonts.regular, T("Circle: close", "Cerchio: chiudi"), card.cx(), card.y + card.h - 34, 20,
                       kWhite.with_alpha(0.55f), gfx::Align::center);
    }

    void load_services()
''')

# ---- descrizione Emby in inglese ----
s = rep(s, '{"Emby", "Media server con Premiere",', '{"Emby", T("Media server with Premiere", "Media server con Premiere"),')

# ---- input: Triangolo apre il QR; con il QR aperto Cerchio chiude ----
s = rep(s, '''        case Page::services:
            update_list_nav(input, feedback, static_cast<int>(services_.size()), services_sel_,
                            6);''', '''        case Page::services:
            if (svcqr_open_) // v8.03: pannello QR aperto
            {
                if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
                    svcqr_close(feedback);
                page_ate_back_ = true;
                break;
            }
            if (input.is_pressed(Action::north) && !services_.empty())
            {
                svcqr_start(services_[static_cast<std::size_t>(services_sel_)], feedback);
                break;
            }
            update_list_nav(input, feedback, static_cast<int>(services_.size()), services_sel_,
                            6);''')

# ---- disegno: icone 3D + testi ----
s = rep(s, '''        ui::text(list, fonts.regular,
                 "Configura gli URL in /data/ps_play/services.cfg (es. url_jellyfin=http://192.168.1.10:8096)",
                 kMargin, 258, 21, kWhite.with_alpha(0.55f));''', '''        draw_hint_line(list, fonts.regular,
                 T("Triangle: sign in with QR  \\xC2\\xB7  or set the URLs in /data/ps_play/services.cfg",
                   "Triangolo: accedi con QR  \\xC2\\xB7  oppure imposta gli URL in /data/ps_play/services.cfg"),
                 kMargin, 258, 21, kWhite.with_alpha(0.55f));''')
s = rep(s, '''            const std::uint32_t svc_ic =
                psplay::load_texture(std::string("/app0/assets/icons/svc_") + s.kind + ".jpg");
            if (svc_ic)
                list.image(svc_ic, {r.cx() - 64, r.y + 36, 128, 128}, gfx::kFullUv, kWhite, 18.0f);
            else
            {
                char initial[2] = {s.name[0], 0};
                ui::text(list, fonts.display, initial, r.cx(), r.y + 128, 88,
                         kWhite.with_alpha(0.9f), gfx::Align::center);
            }''', '''            {
                // v8.03: icona 3D animata (spessore, ombra, luce, riflesso che scorre)
                const float t = static_cast<float>(clock_);
                const bool rm = context_.settings.reduced_motion;
                const float bob = rm ? 0.0f : std::sin(t * 1.6f + i * 0.9f) * (sel ? 6.0f : 3.0f);
                const float isz = sel ? 140.0f : 120.0f;
                const Rect ic{r.cx() - isz * 0.5f, r.y + 36 + (128.0f - isz) * 0.5f + bob + (sel ? -10.0f : 0.0f), isz, isz};
                for (int d = 7; d >= 1; --d) // estrusione
                    list.rounded_rect({ic.x + d * 1.5f, ic.y + d * 2.1f, ic.w, ic.h}, 24,
                                      gfx::mix(s.accent, Color::rgb(0x04060c), 0.5f + d * 0.06f));
                list.shadow({ic.x + 6, ic.y + 24, ic.w, ic.h}, 24, sel ? 34.0f : 24.0f,
                            Color::rgb(0x000000, sel ? 0.65f : 0.45f));
                auto &cc = psplay::CoverCache::get();
                const std::string ip = std::string("/app0/assets/icons/svc_") + s.kind + ".jpg";
                std::uint32_t tex = cc.texture_if_ready(ip);
                if (!tex) cc.texture(ip);
                if (tex)
                    list.image(tex, ic, gfx::kFullUv, kWhite, 24.0f);
                else
                {
                    list.gradient_rect(ic, 24, gfx::mix(s.accent, kWhite, 0.15f), gfx::mix(s.accent, Color::rgb(0x0b0d16), 0.35f));
                    char initial[2] = {s.name[0], 0};
                    ui::text(list, fonts.display, initial, ic.cx(), ic.cy() + isz * 0.28f, isz * 0.62f,
                             kWhite.with_alpha(0.95f), gfx::Align::center);
                }
                list.gradient_rect({ic.x, ic.y, ic.w, ic.h * 0.45f}, 24, kWhite.with_alpha(0.18f), kWhite.with_alpha(0.0f));
                if (!rm)
                {
                    list.push_clip(ic);
                    const float ph = std::fmod(t * 0.45f + i * 0.23f, 1.7f);
                    list.rotated_rect({ic.x - 90 + ph * (ic.w + 180), ic.y - 50, 28, ic.h + 100}, 0, 0.35f,
                                      kWhite.with_alpha(sel ? 0.24f : 0.12f));
                    list.pop_clip();
                }
                list.bordered_rect(ic, 24, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(sel ? 0.45f : 0.18f));
            }''')
s = rep(s, '''        ui::text(list, fonts.regular,
                 "Sinistra/Destra: scorri \\xC2\\xB7 X: apri \\xC2\\xB7 Quadrato: verifica login",
                 960, top + ch + 60, 21, kWhite.with_alpha(0.5f), gfx::Align::center);
    }''', '''        draw_hint_line(list, fonts.regular,
                 T("Left/Right: browse \\xC2\\xB7 X: open \\xC2\\xB7 Triangle: sign in with QR",
                   "Sx/Dx: scorri \\xC2\\xB7 X: apri \\xC2\\xB7 Triangolo: accedi con QR"),
                 960, top + ch + 60, 21, kWhite.with_alpha(0.5f), gfx::Align::center);
        draw_svcqr(list); // v8.03
    }''')

# ---- il modulo di accesso usa utente/password inseriti dal telefono ----
s = rep(s, '''            if (ms_acct_.url.empty())
                ms_acct_.url = cfg_read(psplay::dp("/data/ps_play/services.cfg"), ("url_" + kind).c_str());''',
        '''            if (ms_acct_.url.empty())
                ms_acct_.url = cfg_read(psplay::dp("/data/ps_play/services.cfg"), ("url_" + kind).c_str());
            if (ms_acct_.user.empty()) // v8.03: dati inseriti dal telefono (/svc)
                ms_acct_.user = cfg_read(psplay::dp("/data/ps_play/services.cfg"), ("user_" + kind).c_str());
            if (ms_acct_.pass.empty())
                ms_acct_.pass = cfg_read(psplay::dp("/data/ps_play/services.cfg"), ("pass_" + kind).c_str());''')
save('src/concepts/psplay.cpp', s)
print('patch_v803_b_streaming: ok')
