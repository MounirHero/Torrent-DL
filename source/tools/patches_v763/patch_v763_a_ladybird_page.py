# v7.63: pagina "Ladybird" - fase 4 del browser: fotogrammi da un altro processo, input indietro
#
# Ladybird girera' come payload (elfldr), quindi in un processo separato da PS Play. Questa
# pagina e' il lato PS Play del collegamento, ed e' gia' provabile con un produttore finto:
#  - src/psplay/frameshare.h: protocollo. Blocco condiviso = intestazione + 3 buffer RGBA8
#    (triplo buffer: il produttore non scrive mai nel buffer in lettura), coda di 256 eventi
#    PS Play -> produttore, titolo/URL/stato, battiti di vita nei due sensi. v1: file mappato in
#    /data/ps_play/ladybird (solo funzioni gia' usate dall'app; shm_open no, per non introdurre
#    una funzione di sistema nuova nell'app). Il produttore scrive dove sta il blocco in
#    frames.where, cosi' in futuro si potra' passare alla memoria condivisa.
#  - assets/payloads/ppfs_demo.elf: produttore dimostrativo (pagina con 9 riquadri, cursore,
#    scorrimento, titolo che cambia). Provato sul PC con un consumatore di test in un processo
#    separato: fotogrammi, cursore, Croce, URL, coda piena e chiusura; ASan/UBSan puliti.
#  - pagina: cursore con levetta sinistra o croce direzionale, Croce = clic, L1/R1 e levetta
#    destra = scorrimento, Triangolo = indirizzo (tastiera di sistema), Quadrato = avvia il
#    produttore dimostrativo (invio in sfondo), Options = chiudi il produttore.
#  - tile "Ladybird" in Media & tools, gruppo Strumenti.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'frameshare.h'), os.path.join(ROOT, 'src/psplay/frameshare.h'))
shutil.copyfile(os.path.join(HERE, 'ppfs_demo.elf'), os.path.join(ROOT, 'assets/payloads/ppfs_demo.elf'))

s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/catalog_parse.hpp"  // v7.60
''', '''#include "psplay/catalog_parse.hpp"  // v7.60
#include "psplay/frameshare.h"       // v7.63: fotogrammi di Ladybird da un altro processo
''')
# pagina: elenco, nomi, descrizioni, controlli in compilazione
s = rep(s, '''    winepc, // v7.51
''', '''    winepc, // v7.51
    ladybird, // v7.63
''')
s = rep(s, '"winepc",', '"winepc", "ladybird",')
s = rep(s, '''        "(Wine: programmi Windows)", // v7.59: mancava, descrizioni sfalsate dalla v7.51
''', '''        "(Wine: programmi Windows)", // v7.59: mancava, descrizioni sfalsate dalla v7.51
        "(Ladybird: browser)",       // v7.63
''')
s = rep(s, '''== 37, "kPageNames fuori sync con Page");''', '''== 38, "kPageNames fuori sync con Page"); // v7.63: +ladybird''')
# tile e icona
s = rep(s, '''                            {{"ntdll e wineserver per PS5", d}, {"Moduli Windows (PE) inclusi", d}},
                            "Strumenti", ""});''', '''                            {{"ntdll e wineserver per PS5", d}, {"Moduli Windows (PE) inclusi", d}},
                            "Strumenti", ""});
        // v7.63: Ladybird, browser indipendente; per ora il collegamento con un produttore di prova
        tm.tiles.push_back({"Ladybird", "Browser web indipendente (in sviluppo)", Color::rgb(0xd35400),
                            Page::ladybird, FilesMode::all,
                            {{"Fotogrammi e input fra processi", d}, {"Motore Ladybird per PS5", g}},
                            "Strumenti", ""});''')
s = rep(s, '''            "PKG Install", "Impostazioni", "Wine (PC)"};''', '''            "PKG Install", "Impostazioni", "Wine (PC)", "Ladybird"};''')
s = rep(s, '''            "pkg", "settings", "wine"};''', '''            "pkg", "settings", "wine", "browser"};''')
s = rep(s, '''        for (int i = 0; i < 16; ++i)''', '''        for (int i = 0; i < 17; ++i)''')
# smistamento
s = rep(s, '''            case Page::winepc: // v7.51
                draw_winepc(list);
                break;''', '''            case Page::winepc: // v7.51
                draw_winepc(list);
                break;
            case Page::ladybird: // v7.63
                draw_ladybird(list);
                break;''')
s = rep(s, '''        case Page::winepc: // v7.51
            update_winepc(input, feedback);
            break;''', '''        case Page::winepc: // v7.51
            update_winepc(input, feedback);
            break;
        case Page::ladybird: // v7.63
            update_ladybird(input, feedback);
            break;''')
# indirizzo dalla tastiera
s = rep(s, '''        if (kbd_target_ >= 30 && kbd_target_ <= 32) // v7.30: campi dell'accesso ai servizi''', '''        if (kbd_target_ == 40) // v7.63: indirizzo per Ladybird
        {
            lb_navigate(q, feedback);
            return;
        }
        if (kbd_target_ >= 30 && kbd_target_ <= 32) // v7.30: campi dell'accesso ai servizi''')

# funzioni della pagina
s = rep(s, '''    void update_devtools(const InputFrame &input, app::Feedback &feedback)
    {''', '''    // ---------------- v7.63: Ladybird (fase 4: fotogrammi da un altro processo) ----------------
    void lb_disconnect()
    {
        if (lb_h_)
            ::munmap(lb_h_, lb_size_);
        lb_h_ = nullptr;
        lb_size_ = 0;
        lb_seq_ = 0;
    }
    void lb_try_connect()
    {
        size_t sz = 0;
        if (ppfs_header *h = ppfs_open(&sz))
        {
            lb_h_ = h;
            lb_size_ = sz;
            lb_seq_ = h->frame_seq - 1u; // forza il primo caricamento
            lb_beat_seen_ = h->producer_beat;
            lb_stale_t_ = 0.0f;
            lb_cx_ = static_cast<float>(h->width) / 2;
            lb_cy_ = static_cast<float>(h->height) / 2;
            PPL_I("ladybird", "collegato: %ux%u, %zu byte", h->width, h->height, sz);
        }
    }
    void lb_upload()
    {
        ppfs_header *h = lb_h_;
        if (!h || h->frame_seq == lb_seq_)
            return;
        h->reading = h->front; // il produttore non scrivera' in questo buffer
        ppfs_barrier();
        const uint8_t *px = ppfs_buffer(h, h->reading);
        if (!lb_tex_ || lb_tex_w_ != h->width || lb_tex_h_ != h->height)
        {
            if (!lb_tex_)
                glGenTextures(1, &lb_tex_);
            glBindTexture(GL_TEXTURE_2D, lb_tex_);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, h->width, h->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            lb_tex_w_ = h->width;
            lb_tex_h_ = h->height;
        }
        else
        {
            glBindTexture(GL_TEXTURE_2D, lb_tex_);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, h->width, h->height, GL_RGBA, GL_UNSIGNED_BYTE, px);
        }
        ppfs_barrier();
        h->reading = 0xFFFFFFFFu;
        lb_frames_ += h->frame_seq - lb_seq_;
        lb_seq_ = h->frame_seq;
    }
    void lb_navigate(const std::string &url, app::Feedback &feedback)
    {
        if (!lb_h_ || url.empty())
            return;
        std::snprintf(lb_h_->cmd_url, sizeof(lb_h_->cmd_url), "%s", url.c_str());
        ppfs_push_event(lb_h_, PPFS_EV_NAVIGATE, 0, 0, 0);
        feedback.play(audio::Cue::open, 0.8f);
    }
    struct LbJob
    {
        PsPlay *self;
        std::string elf;
    };
    static void *lb_send_worker(void *arg)
    {
        LbJob *j = static_cast<LbJob *>(arg);
        const std::string r = wine_push_elf(j->elf, 15);
        PPL_I("ladybird", "avvio del produttore %s -> elfldr :9021: %s", j->elf.c_str(), r.c_str());
        ::pthread_mutex_lock(&j->self->gd_mx_);
        j->self->lb_result_ = r;
        ::pthread_mutex_unlock(&j->self->gd_mx_);
        j->self->lb_busy_ = false;
        delete j;
        return nullptr;
    }
    void update_ladybird(const InputFrame &input, app::Feedback &feedback)
    {
        const float dt = fm_dt_ > 0.0f ? fm_dt_ : 1.0f / 60.0f;
        {
            std::string r;
            ::pthread_mutex_lock(&gd_mx_);
            r.swap(lb_result_);
            ::pthread_mutex_unlock(&gd_mx_);
            if (!r.empty())
                lb_note_ = r == "ok" ? T("Producer started", "Produttore avviato")
                                     : T("elfldr did not accept the payload", "elfldr non ha accettato il payload");
        }
        if (!lb_h_ && (lb_retry_t_ -= dt) <= 0.0f)
        {
            lb_retry_t_ = 1.0f;
            lb_try_connect();
        }
        ppfs_header *h = lb_h_;
        if (h)
        {
            if ((lb_beat_t_ += dt) >= 0.5f) // battito verso il produttore
            {
                lb_beat_t_ = 0.0f;
                h->consumer_beat = h->consumer_beat + 1u;
            }
            if (h->producer_beat != lb_beat_seen_)
            {
                lb_beat_seen_ = h->producer_beat;
                lb_stale_t_ = 0.0f;
            }
            else
                lb_stale_t_ += dt;
            if ((lb_fps_t_ += dt) >= 1.0f)
            {
                lb_fps_ = static_cast<int>(lb_frames_ / lb_fps_t_);
                lb_frames_ = 0;
                lb_fps_t_ = 0.0f;
            }
            lb_upload();
            // cursore: levetta sinistra (analogica) o croce direzionale (passi)
            const float W = static_cast<float>(h->width), H = static_cast<float>(h->height);
            float nx = lb_cx_ + input.stick_x * 900.0f * dt, ny = lb_cy_ + input.stick_y * 900.0f * dt;
            if (!input.nav_from_stick)
            {
                if (input.nav == Direction::left) nx -= 40;
                if (input.nav == Direction::right) nx += 40;
                if (input.nav == Direction::up) ny -= 40;
                if (input.nav == Direction::down) ny += 40;
            }
            nx = std::clamp(nx, 0.0f, W - 1);
            ny = std::clamp(ny, 0.0f, H - 1);
            if (static_cast<int>(nx) != static_cast<int>(lb_cx_) || static_cast<int>(ny) != static_cast<int>(lb_cy_))
                ppfs_push_event(h, PPFS_EV_POINTER_MOVE, static_cast<int>(nx), static_cast<int>(ny), 0);
            lb_cx_ = nx;
            lb_cy_ = ny;
            if (input.is_pressed(Action::confirm))
            {
                ppfs_push_event(h, PPFS_EV_BUTTON_DOWN, static_cast<int>(lb_cx_), static_cast<int>(lb_cy_), PPFS_BTN_CROSS);
                ppfs_push_event(h, PPFS_EV_BUTTON_UP, static_cast<int>(lb_cx_), static_cast<int>(lb_cy_), PPFS_BTN_CROSS);
                feedback.play(audio::Cue::select, 0.6f);
            }
            if (input.is_pressed(Action::page_prev))
                ppfs_push_event(h, PPFS_EV_BUTTON_DOWN, 0, 0, PPFS_BTN_L1);
            if (input.is_pressed(Action::page_next))
                ppfs_push_event(h, PPFS_EV_BUTTON_DOWN, 0, 0, PPFS_BTN_R1);
            if (std::fabs(input.stick2_y) > 0.2f)
                ppfs_push_event(h, PPFS_EV_SCROLL, 0, static_cast<int>(input.stick2_y * 30.0f), 0);
            if (input.is_pressed(Action::north))
                kbd_open(40, feedback, std::string(h->url));
            if (input.is_pressed(Action::menu))
            {
                ppfs_push_event(h, PPFS_EV_QUIT, 0, 0, 0);
                lb_note_ = T("Producer closed", "Produttore chiuso");
            }
            // produttore chiuso (battito azzerato) o fermo da 10 s: si stacca e si riprova
            if (h->producer_beat == 0 && h->frame_seq > 0 && lb_stale_t_ > 1.5f)
                lb_disconnect();
            else if (lb_stale_t_ > 10.0f)
            {
                lb_note_ = T("Producer not responding", "Il produttore non risponde");
                lb_disconnect();
            }
        }
        if (input.is_pressed(Action::west) && !lb_busy_)
        {
            const char *elf = "/app0/assets/payloads/ppfs_demo.elf";
            if (::access(elf, R_OK) != 0)
                lb_note_ = T("ppfs_demo.elf not found", "ppfs_demo.elf non trovato");
            else
            {
                lb_busy_ = true;
                lb_note_ = T("Starting the demo producer...", "Avvio del produttore dimostrativo...");
                if (!psplay::spawn_worker("lb_send", &PsPlay::lb_send_worker, new LbJob{this, elf}))
                    lb_busy_ = false;
            }
            feedback.play(audio::Cue::open, 0.8f);
        }
    }
    void draw_ladybird(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        page_header(list, T("Media & tools", "Media & tools"), "Ladybird");
        const ppfs_header *h = lb_h_;
        const Rect area{160, 175, 1600, 900};
        list.rounded_rect(area, 12, Color::rgb(0x0b0e17, 0.95f));
        if (h && lb_tex_)
        {
            list.image(lb_tex_, area, gfx::kFullUv, kWhite, 12);
            // cursore di PS Play sopra il fotogramma
            const float sx = area.x + lb_cx_ * area.w / static_cast<float>(h->width);
            const float sy = area.y + lb_cy_ * area.h / static_cast<float>(h->height);
            list.circle(sx, sy, 9, Color::rgb(0xffffff, 0.35f));
            list.circle(sx, sy, 4, page_accent_);
            char top[600];
            std::snprintf(top, sizeof(top), "%s  \\xC2\\xB7  %s", h->title, h->url);
            ui::text(list, fonts.semibold, top, 160, 160, 20, kWhite.with_alpha(0.9f));
            char st[400];
            std::snprintf(st, sizeof(st), "%s  \\xC2\\xB7  %d fps  \\xC2\\xB7  %ux%u%s", h->status, lb_fps_, h->width,
                          h->height, lb_stale_t_ > 3.0f ? T("  \\xC2\\xB7  producer silent", "  \\xC2\\xB7  produttore silenzioso") : "");
            ui::text(list, fonts.regular, st, 160, 1100, 18, kWhite.with_alpha(0.6f));
        }
        else
            ui::paragraph(list, fonts.regular,
                          T("Not connected. Ladybird will run as a payload and send its frames here. To test the "
                            "connection now press Square: a demo producer draws a page and reacts to the controller.",
                            "Non collegato. Ladybird girera' come payload e mandera' qui i suoi fotogrammi. Per provare "
                            "subito il collegamento premi Quadrato: un produttore dimostrativo disegna una pagina e "
                            "reagisce al controller."),
                          220, 560, 24, 1480, 36, kWhite.with_alpha(0.7f), 4);
        ui::text(list, fonts.regular,
                 !lb_note_.empty() ? lb_note_.c_str()
                                   : T("Stick/D-pad: cursor  \\xC2\\xB7  Cross: click  \\xC2\\xB7  L1/R1, right stick: scroll  \\xC2\\xB7  "
                                       "Triangle: address  \\xC2\\xB7  Square: demo  \\xC2\\xB7  Options: close",
                                       "Levetta/croce: cursore  \\xC2\\xB7  Croce: clic  \\xC2\\xB7  L1/R1, levetta destra: scorri  \\xC2\\xB7  "
                                       "Triangolo: indirizzo  \\xC2\\xB7  Quadrato: demo  \\xC2\\xB7  Options: chiudi"),
                 160, 1135, 18, lb_note_.empty() ? kWhite.with_alpha(0.5f) : page_accent_);
    }

    void update_devtools(const InputFrame &input, app::Feedback &feedback)
    {''')
s = rep(s, '''    std::string wine_trace_;             // v7.61: passi dentro Wine''', '''    std::string wine_trace_;             // v7.61: passi dentro Wine
    ppfs_header *lb_h_ = nullptr;        // v7.63: Ladybird, blocco dei fotogrammi
    size_t lb_size_ = 0;
    std::uint32_t lb_seq_ = 0, lb_beat_seen_ = 0, lb_frames_ = 0;
    GLuint lb_tex_ = 0;
    std::uint32_t lb_tex_w_ = 0, lb_tex_h_ = 0;
    float lb_retry_t_ = 0.0f, lb_beat_t_ = 0.0f, lb_stale_t_ = 0.0f, lb_fps_t_ = 0.0f;
    float lb_cx_ = 0.0f, lb_cy_ = 0.0f;
    int lb_fps_ = 0;
    std::string lb_note_, lb_result_;
    std::atomic<bool> lb_busy_{false};''')
save('src/concepts/psplay.cpp', s)
print('patch_v763_a_ladybird_page: ok')
