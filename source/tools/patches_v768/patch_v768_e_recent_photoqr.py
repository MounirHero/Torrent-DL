# v7.68 (e): Recenti e QR delle foto
#  - Recenti mostra solo i media (audio, video, stream, IPTV): niente foto ne' emulatori
#  - scorrimento di Recenti: la navigazione usava righe da 300 px (valore predefinito) mentre
#    le righe sono da 100: ogni passo spostava la lista di quasi quattro righe. Stesso
#    allineamento per la griglia delle foto (righe da 242 px)
#  - menu della foto (Options): "Scarica sul telefono (QR)", con il link scritto sotto per il
#    PC (usa /api/download della WebUI, gia' esistente); voci del menu tradotte
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# Recenti: solo media
s = rep(s, '''            const std::size_t p1 = s.find('|');
            const std::size_t p2 = s.rfind('|');
            if (p1 == std::string::npos || p2 == p1)
                continue;
            history_.push_back({s.substr(p1 + 1, p2 - p1 - 1), s.substr(p2 + 1)});''', '''            const std::size_t p1 = s.find('|');
            const std::size_t p2 = s.rfind('|');
            if (p1 == std::string::npos || p2 == p1)
                continue;
            // v7.68: Recenti = solo media (musica, video, stream, IPTV)
            const std::string type = s.substr(0, p1);
            if (type != "audio" && type != "video" && type != "stream" && type != "iptv")
                continue;
            history_.push_back({s.substr(p1 + 1, p2 - p1 - 1), s.substr(p2 + 1)});''')
# scorrimento
s = rep(s, '''            update_list_nav(input, feedback, static_cast<int>(history_.size()), files_sel_, 1);''',
        '''            update_list_nav(input, feedback, static_cast<int>(history_.size()), files_sel_, 1,
                            100.0f); // v7.68: altezza vera delle righe (prima 300: scorreva troppo)''')
s = rep(s, '''                update_list_nav(input, feedback, static_cast<int>(photos_nav.size()),
                                grid_sel_, 5);''', '''                update_list_nav(input, feedback, static_cast<int>(photos_nav.size()),
                                grid_sel_, 5, 242.0f); // v7.68: passo vero della griglia''')
# menu foto
s = rep(s, '''        kAuxPkgInstall,
        kAuxPkgDelete
    };''', '''        kAuxPkgInstall,
        kAuxPkgDelete,
        kAuxQr // v7.68: scarica la foto sul telefono
    };''')
s = rep(s, '''        add("Imposta come sfondo", kAuxWallpaper, !has_ext(aux_target_.c_str(), {"jpg", "jpeg", "png"}), false);
        add("Rinomina", kAuxRename, sys, false);
        add("Elimina", kAuxDelete, sys, true);''', '''        add(T("Download to phone (QR)", "Scarica sul telefono (QR)"), kAuxQr, false, false);
        add(T("Set as wallpaper", "Imposta come sfondo"), kAuxWallpaper, !has_ext(aux_target_.c_str(), {"jpg", "jpeg", "png"}), false);
        add(T("Rename", "Rinomina"), kAuxRename, sys, false);
        add(T("Delete", "Elimina"), kAuxDelete, sys, true);''')
s = rep(s, '''                else if (tag == kAuxRename)
                    kbd_open(11, feedback);''', '''                else if (tag == kAuxQr)
                {
                    gal_qr_path_ = aux_target_;
                    feedback.play(audio::Cue::open, 0.9f);
                }
                else if (tag == kAuxRename)
                    kbd_open(11, feedback);''')
s = rep(s, '''    bool gallery_actions(const InputFrame &input, app::Feedback &feedback)
    {
        aux_setup(feedback);''', '''    // v7.68: indirizzo per scaricare un file dalla WebUI (percent-encoding completo)
    std::string download_url(const std::string &path) const
    {
        const std::string base = webpanel_.url();
        if (base.empty())
            return "";
        static const char *hex = "0123456789ABCDEF";
        std::string q;
        for (const unsigned char c : path)
        {
            if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~')
                q += static_cast<char>(c);
            else
            {
                q += '%';
                q += hex[c >> 4];
                q += hex[c & 15];
            }
        }
        return base + "/api/download?path=" + q;
    }
    std::string gal_qr_path_; // v7.68: foto mostrata con il QR (vuoto = nessuno)

    bool gallery_actions(const InputFrame &input, app::Feedback &feedback)
    {
        if (!gal_qr_path_.empty()) // v7.68: il QR copre la griglia finche' non si chiude
        {
            if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm) ||
                input.is_pressed(Action::menu))
            {
                gal_qr_path_.clear();
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return true;
        }
        aux_setup(feedback);''')
# disegno del QR in fondo a draw_gallery
n = s.index('    void draw_gallery(gfx::DrawList &list) const\n')
m = s.index('\n    void draw_music(gfx::DrawList &list) const', n)
body = s[n:m]
tail = '''                ui::text(list, sel ? fonts.semibold : fonts.regular, name.c_str(), r.x + 16,
                         r.y + r.h - 24, 19, kWhite.with_alpha(sel ? 1.0f : 0.7f));
            }
        }
    }
'''
assert body.endswith(tail), body[-300:]
body = body[:-len(tail)] + '''                ui::text(list, sel ? fonts.semibold : fonts.regular, name.c_str(), r.x + 16,
                         r.y + r.h - 24, 19, kWhite.with_alpha(sel ? 1.0f : 0.7f));
            }
        }
        if (!gal_qr_path_.empty()) // v7.68: QR per scaricare la foto
        {
            list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.78f));
            const Rect card{560, 190, 800, 700};
            list.rounded_rect(card, 28, Color::rgb(0x0d1220, 0.98f));
            list.bordered_rect(card, 28, Color::rgb(0x000000, 0.0f), 2, page_accent_.with_alpha(0.6f));
            const std::string name = gal_qr_path_.substr(gal_qr_path_.rfind('/') + 1);
            ui::text(list, fonts.display, T("Download to phone", "Scarica sul telefono"), card.cx(), card.y + 70, 38,
                     kWhite, gfx::Align::center);
            ui::text(list, fonts.regular, name.c_str(), card.cx(), card.y + 112, 22, kWhite.with_alpha(0.6f),
                     gfx::Align::center);
            const std::string url = download_url(gal_qr_path_);
            if (url.empty())
                ui::text(list, fonts.regular, T("Network not available", "Rete non disponibile"), card.cx(),
                         card.y + 360, 26, kWhite.with_alpha(0.7f), gfx::Align::center);
            else
            {
                draw_qr_small(list, url, card.cx() - 170, card.y + 150, 340);
                ui::text(list, fonts.regular, T("From a PC, open:", "Dal PC apri:"), card.cx(), card.y + 545, 22,
                         kWhite.with_alpha(0.6f), gfx::Align::center);
                // il link intero, a capo ogni 62 caratteri (troncato sarebbe inutilizzabile)
                for (std::size_t at = 0, line = 0; at < url.size() && line < 3; at += 62, ++line)
                    ui::text(list, fonts.semibold, url.substr(at, 62).c_str(), card.cx(),
                             card.y + 583 + 26.0f * static_cast<float>(line), 20, page_accent_, gfx::Align::center);
            }
            ui::text(list, fonts.regular, T("Circle / Cross: close", "Cerchio / Croce: chiudi"), card.cx(),
                     card.y + 672, 20, kWhite.with_alpha(0.5f), gfx::Align::center);
        }
    }
'''
s = s[:n] + body + s[m:]
save('src/concepts/psplay.cpp', s)
print('patch_v768_e_recent_photoqr: ok')
