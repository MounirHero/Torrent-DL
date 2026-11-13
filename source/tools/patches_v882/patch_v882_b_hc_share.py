# v8.82 (b): review of (a) and gallery sharing.
#  - High contrast: hc_color raised every text with alpha < 0.9 to 0.9, so text kept almost invisible on purpose (fades,
#    ghost text) would have become solid. Only faint text (alpha 0.2 or more) is made solid now.
#  - Gallery sharing (QR): in the photo viewer Triangle shows a QR with the Web Panel link of the file (the phone, on the same
#    Wi-Fi, opens or saves it); Triangle or Circle closes it. AirDrop / Quick Share / Wi-Fi Direct are not reachable from
#    PS5 homebrew (Apple AWDL and signed identities; BLE + Wi-Fi Direct control) - see the handoff.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
f = load('src/ui/fonts.hpp')
f = rep(f, '''inline gfx::Color hc_color(gfx::Color c) { if (g_high_contrast && c.a < 0.9f) c.a = 0.9f; return c; }''',
        '''inline gfx::Color hc_color(gfx::Color c) { if (g_high_contrast && c.a >= 0.2f && c.a < 0.9f) c.a = 0.9f; return c; } // v8.82 (b): faint text only, hidden text stays hidden''')
save('src/ui/fonts.hpp', f)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        case Page::player:
            if (input.is_pressed(Action::back) && photo_from_gallery_) // v7.84: torna all'album''', '''        case Page::player:
            if (input.is_pressed(Action::north) && !media_path_.empty() && media_path_.rfind("http", 0) != 0) // v8.82: share (QR)
            {
                player_share_ = !player_share_;
                feedback.play(player_share_ ? audio::Cue::modal_open : audio::Cue::modal_close, 0.85f);
                break;
            }
            if (player_share_ && input.is_pressed(Action::back)) { player_share_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); break; }
            if (input.is_pressed(Action::back) && photo_from_gallery_) // v7.84: torna all'album''')
s = rep(s, '''        draw_voice(frame.overlay); // v8.72: "Listening..." while L3 is held''', '''        draw_voice(frame.overlay); // v8.72: "Listening..." while L3 is held
        if (page_ == Page::player && player_share_) draw_share_qr(frame.overlay); // v8.82: share the photo or video by QR''')
impl = r'''    // ================= v8.82 (b): share a gallery file by QR =================
    bool player_share_ = false;
    void draw_share_qr(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        std::string base = webpanel_.url();
        while (!base.empty() && base.back() == '/') base.pop_back();
        if (base.empty()) return;
        const std::string url = base + "/api/fs/get?inline=1&path=" + url_enc(media_path_);
        const Rect r{1920 - 560, 180, 500, 640};
        list.shadow({r.x, r.y + 12, r.w, r.h}, 26, 40, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(r, 26, Color::rgb(0x0b0e17, 0.96f));
        list.bordered_rect(r, 26, Color::rgb(0x000000, 0.0f), 2, page_accent_);
        ui::text(list, fonts.display, T("Share", "Condividi"), r.x + 36, r.y + 66, 38, kWhite);
        list.rounded_rect({r.x + 70, r.y + 96, 360, 360}, 18, kWhite);
        draw_qr_small(list, url, r.x + 80, r.y + 106, 340);
        ui::paragraph(list, fonts.regular, T("Scan with your phone on the same Wi-Fi to open or save this file.",
                                             "Inquadra con il telefono sulla stessa rete Wi-Fi per aprire o salvare il file."),
                      r.x + 36, r.y + 500, 20, r.w - 72, 28, kWhite.with_alpha(0.8f), 3);
        const std::string nm = media_path_.substr(media_path_.find_last_of('/') + 1);
        const std::string fit = fonts.semibold.font ? fonts.semibold.font->fit(nm, 18, r.w - 72) : nm;
        ui::text(list, fonts.semibold, fit.c_str(), r.x + 36, r.y + 588, 18, page_accent_);
        ui::text(list, fonts.regular, T("Triangle / Circle: close", "Triangolo / Cerchio: chiudi"), r.x + 36, r.y + 618, 16, kWhite.with_alpha(0.5f));
    }
'''
s = rep(s, '    // ================= v8.82: navigation history, settings index, notification center =================', impl + '    // ================= v8.82: navigation history, settings index, notification center =================')
save('src/concepts/psplay.cpp', s)
print('patch_v882_b_hc_share: ok')
