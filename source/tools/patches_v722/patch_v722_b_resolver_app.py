# v7.22: risolutore assistito, lato app e motore
#  - motore: messaggio "serve il telefono: Croce per sbloccare" sulle voci bloccate
#  - app: ogni secondo pubblica le voci bloccate per /psres; i link diretti arrivati dal telefono
#    sostituiscono la voce (rimossa e riaggiunta col link del file, stessa cartella ed etichetta)
#  - pagina Download: badge RISOLVI; Croce su una voce bloccata apre il QR verso /psres?id=N
#    con i passaggi; il pannello si chiude da solo quando arriva il link
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel):
    return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s):
    io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:70], s.count(old))
    return s.replace(old, new)

e = load('src/ppcore/pp_dl_engine.c')
e = rep(e, '''"serve il browser (captcha/Cloudflare): usa il tunnel dallo shop"''',
        '''"serve il telefono (captcha/Cloudflare): Croce per sbloccare"''')
e = rep(e, '''    if (err && strstr(err, "serve il browser")) return 0; /* v7.21: inutile riprovare */''',
        '''    if (err && strstr(err, "serve il telefono")) return 0; /* v7.21: inutile riprovare */''')
save('src/ppcore/pp_dl_engine.c', e)

s = load('src/concepts/psplay.cpp')
# tick: pubblica le voci bloccate e applica i link arrivati
s = rep(s, '''        if (ppcore_take_done_sound())
            feedback.play(audio::Cue::open, 0.7f, 0.0f, 1.25f);''', '''        if (ppcore_take_done_sound())
            feedback.play(audio::Cue::open, 0.7f, 0.0f, 1.25f);
        dlres_tick(feedback); // v7.22: risolutore assistito dal telefono''', 1)
s = rep(s, '''    void dl_tick(app::Feedback &feedback)
    {''', '''    // ---------------- v7.22: risolutore assistito (Cloudflare/captcha) ----------------
    static bool dl_blocked(const pp_dl_info &d)
    {
        return d.state == PP_DL_ERROR && std::strstr(d.err, "serve il telefono") != nullptr;
    }
    void dlres_tick(app::Feedback &feedback)
    {
        dlres_pub_ -= 1.0f / 60.0f;
        if (dlres_pub_ <= 0.0f)
        {
            dlres_pub_ = 1.0f;
            pp_dl_info info[PP_DL_MAX_ITEMS];
            const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
            std::vector<ppw::ResItem> items;
            for (int i = 0; i < n; ++i)
                if (dl_blocked(info[i]))
                    items.push_back({info[i].id, info[i].label, info[i].url});
            ppw::publish_blocked(std::move(items));
        }
        for (const auto &r : ppw::take_resolved())
        {
            pp_dl_info info[PP_DL_MAX_ITEMS];
            const int n = pp_dl_list(info, PP_DL_MAX_ITEMS);
            for (int i = 0; i < n; ++i)
            {
                if (info[i].id != r.first || !dl_blocked(info[i]))
                    continue;
                std::string dir = info[i].dest;
                const std::size_t sl = dir.rfind('/');
                dir = sl == std::string::npos ? std::string(psplay::dp("/data/ps_play/downloads")) : dir.substr(0, sl);
                const std::string label = info[i].label;
                pp_dl_remove(info[i].id);
                const int nid = pp_dl_add_ex(r.second.c_str(), dir.c_str(), nullptr, label.c_str(), "PHONE", 0);
                PPL_I("resolver", "sblocco dal telefono: '%s' riparte dal link diretto (id %d -> %d)",
                      label.c_str(), r.first, nid);
                dl_note_ = "Sbloccato dal telefono: " + label;
                if (dlres_id_ == r.first)
                    dlres_id_ = 0;
                dl_dirty_ = true;
                feedback.play(audio::Cue::select, 0.8f);
                break;
            }
        }
    }
    void draw_dlres_overlay(app::Frame &frame) const
    {
        if (!dlres_id_ || page_ != Page::downloads)
            return;
        gfx::DrawList &list = frame.overlay;
        list.rounded_rect({0, 0, 1920, 1080}, 0.0f, Color::rgb(0x000000, 0.72f));
        const Rect r{360, 150, 1200, 780};
        list.rounded_rect(r, 28, Color::rgb(0x0f1424, 0.98f));
        list.bordered_rect(r, 28, Color::rgb(0x000000, 0.0f), 2.0f, page_accent_.with_alpha(0.6f));
        ui::text(list, context_.fonts.semibold, "Sblocca dal telefono", r.x + 50, r.y + 70, 34, kWhite);
        ui::paragraph(list, context_.fonts.regular, dlres_label_.c_str(), r.x + 50, r.y + 110, 22, 640, 30,
                      kWhite.with_alpha(0.6f), 2);
        const std::string base = webpanel_.url();
        if (!base.empty())
        {
            const std::string url = base + "/psres?id=" + std::to_string(dlres_id_);
            draw_qr_small(list, url, r.x + r.w - 430, r.y + 60, 380);
            ui::paragraph(list, context_.fonts.regular, url.c_str(), r.x + r.w - 430, r.y + 480, 20, 380, 28,
                          kWhite.with_alpha(0.85f), 2);
        }
        static const char *kSteps[] = {
            "1. Inquadra il QR con il telefono (stessa rete Wi-Fi).",
            "2. Tocca \\"Apri la pagina\\" e supera la verifica (Cloudflare/captcha).",
            "3. Avvia il download sul telefono, poi tieni premuto sul download e scegli \\"Copia link\\".",
            "4. Incolla il link nella pagina e tocca \\"Invia alla PS5\\": il download riparte qui.",
        };
        float y = r.y + 190;
        for (const char *st : kSteps)
        {
            ui::paragraph(list, context_.fonts.regular, st, r.x + 50, y, 22, 640, 31, kWhite.with_alpha(0.9f), 3);
            y += 100;
        }
        ui::text(list, context_.fonts.regular, "Il pannello si chiude da solo quando arriva il link  \\xC2\\xB7  "
                 "Cerchio per chiudere", r.x + 50, r.y + r.h - 40, 18, kWhite.with_alpha(0.45f));
    }

    void dl_tick(app::Feedback &feedback)
    {''')
# badge
s = rep(s, '''            it.badge = d.state == PP_DL_PAUSED ? "PAUSA" : d.state == PP_DL_DONE ? "FATTO"
                       : d.state == PP_DL_ERROR ? "ERRORE" : "";''', '''            it.badge = d.state == PP_DL_PAUSED ? "PAUSA" : d.state == PP_DL_DONE ? "FATTO"
                       : dl_blocked(d) ? "RISOLVI" // v7.22
                       : d.state == PP_DL_ERROR ? "ERRORE" : "";''')
# input: pannello aperto e Croce su voce bloccata
s = rep(s, '''    void update_dl_page(const InputFrame &input, app::Feedback &feedback)
    {''', '''    void update_dl_page(const InputFrame &input, app::Feedback &feedback)
    {
        if (dlres_id_) // v7.22: pannello di sblocco aperto
        {
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
            {
                dlres_id_ = 0;
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }''')
s = rep(s, '''            if (d->state == PP_DL_ACTIVE || d->state == PP_DL_QUEUED)
                pp_dl_pause(d->id);
            else if (d->state == PP_DL_PAUSED || d->state == PP_DL_ERROR)''', '''            if (dl_blocked(*d)) // v7.22: si sblocca dal telefono
            {
                dlres_id_ = d->id;
                dlres_label_ = d->label;
                feedback.play(audio::Cue::modal_open, 0.8f);
                return;
            }
            if (d->state == PP_DL_ACTIVE || d->state == PP_DL_QUEUED)
                pp_dl_pause(d->id);
            else if (d->state == PP_DL_PAUSED || d->state == PP_DL_ERROR)''')
s = rep(s, '''        draw_aux_overlay(frame);    // v7.14: menu e conferme di galleria e PKG''',
        '''        draw_aux_overlay(frame);    // v7.14: menu e conferme di galleria e PKG
        draw_dlres_overlay(frame);  // v7.22: sblocco dal telefono''')
s = rep(s, '''    bool pkg_was_installing_ = false; // v7.20''', '''    bool pkg_was_installing_ = false; // v7.20
    int dlres_id_ = 0;                // v7.22: voce in sblocco dal telefono
    std::string dlres_label_;
    float dlres_pub_ = 0.5f;''')
for a, b in [('psplay::log::init("PS Play Native GL v7.21");', 'psplay::log::init("PS Play Native GL v7.22");'),
             ('"PS Play Native GL v7.21 avviato, root="', '"PS Play Native GL v7.22 avviato, root="')]:
    s = rep(s, a, b)
save('src/concepts/psplay.cpp', s)
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.007.021"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.007.021"', '"contentVersion": "01.007.022"'))
print('patch_v722_b_resolver_app: ok')
