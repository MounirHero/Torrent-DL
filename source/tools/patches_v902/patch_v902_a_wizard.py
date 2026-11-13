# v9.02 (a): the first-start setup = language, profile name, avatar + a controls guide (user, for beta1).
#  The old steps 3-8 (accent colour, then five pages of file paths - some out of date, e.g. stremio.cfg) are replaced by a
#  six-page guide, each with an animated mock-up of the screen it explains: moving around the home, the top bar,
#  notifications and quick controls, arranging the home, every page (and emulator games), the web panel. Every control
#  named was checked in the code (update_home, the v9.01 top bar, notifications, tile drag, emulator exit/menu).
#  Still 9 steps (Cross next, Options skip); the accent stays Blue by default (v9.00) and is in Settings.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# 1. no accent step any more
a = s.index('        if (wizard_step_ == 3 && delta)\n        {\n            accent_idx_ = (accent_idx_ + delta + kAccN) % kAccN;')
b = s.index('            return;\n        }\n', a) + len('            return;\n        }\n')
s = s[:a] + s[b:]
# 2. titles and texts
a = s.index('        static const char *const kTitleEn[9] = {')
b = s.index('        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,\n                          Color::rgb(0x07090f, 0.97f));', a)
s = s[:a] + r'''        // v9.02: language, name, avatar, then a six-page controls guide (each with a mock-up of its screen)
        static const char *const kTitleEn[9] = {
            "Choose your language", "Profile name", "Pick an avatar", "Moving around", "The top bar",
            "Notifications and quick controls", "Arrange your home", "In every page", "From your phone or PC"};
        static const char *const kTitleIt[9] = {
            "Scegli la lingua", "Nome del profilo", "Scegli un avatar", "Muoversi nella home", "La barra in alto",
            "Notifiche e controlli rapidi", "Sistema la tua home", "In ogni pagina", "Dal telefono o dal PC"};
        static const char *const kBodyEn[9] = {
            "Use LEFT/RIGHT to switch language. You can change it later in Settings > Profile.",
            "Type your profile name with the on-screen keyboard (Square).",
            "Pick the avatar shown with your profile. LEFT/RIGHT to browse.",
            "Move between the tiles with the D-pad or the left stick and press Cross to open one. L1 and R1 switch between "
            "Games and Media & tools. Triangle opens the search: it finds games, music, settings and pages.",
            "From the tiles go Up to the section titles, then Right along the top bar: notifications, search, settings, your "
            "profile and the clock. Cross opens the one you are on; on the clock it starts the screensaver.",
            "Press the touchpad to open the notifications: downloads, news and what is playing. Volume and brightness are at "
            "the top: go Up from the first notification, then Left and Right. Square removes a notification.",
            "Hold Cross on a tile to pick it up, move it with the D-pad and let go to drop it (Circle cancels). L2 and R2 "
            "move the selected tile too. Square hides a tile; Settings > System shows the hidden ones again.",
            "Circle takes you back to the home; hold it to go home from anywhere. In emulator games Circle is the game's "
            "button: press L3 and R3 together to leave the game, or the touchpad for its menu.",
            "Open the web panel on your phone or PC at the address shown here: send links to play, manage files, catalogs, "
            "downloads and streaming. Settings > Network > Sharing & remote has a PIN and a secure panel."};
        static const char *const kBodyIt[9] = {
            "Usa SX/DX per cambiare lingua. Potrai cambiarla in Impostazioni > Profilo.",
            "Scrivi il nome del profilo con la tastiera a schermo (Quadrato).",
            "Scegli l'avatar del profilo. SX/DX per sfogliarli.",
            "Spostati tra le tessere con le frecce o la levetta sinistra e premi Croce per aprirne una. L1 e R1 passano tra "
            "Games e Media & tools. Triangolo apre la ricerca: trova giochi, musica, impostazioni e pagine.",
            "Dalle tessere vai Su fino ai titoli delle sezioni, poi a Destra lungo la barra in alto: notifiche, ricerca, "
            "impostazioni, profilo e orologio. Croce apre quella su cui sei; sull'orologio avvia il salvaschermo.",
            "Premi il touchpad per aprire le notifiche: download, notizie e cosa sta suonando. Volume e luminosita' sono in "
            "cima: vai Su dalla prima notifica, poi Sinistra e Destra. Quadrato rimuove una notifica.",
            "Tieni premuto Croce su una tessera per sollevarla, spostala con le frecce e lascia per posarla (Cerchio annulla). "
            "Anche L2 e R2 spostano la tessera scelta. Quadrato nasconde una tessera; Impostazioni > Sistema le rimostra.",
            "Cerchio ti riporta alla home; tienilo premuto per tornarci da ovunque. Nei giochi degli emulatori Cerchio e' un "
            "tasto del gioco: premi L3 e R3 insieme per uscire, o il touchpad per il suo menu.",
            "Apri il pannello web dal telefono o dal PC all'indirizzo che vedi qui: invia link da riprodurre, gestisci file, "
            "cataloghi, download e streaming. In Impostazioni > Rete > Condivisione e remoto ci sono PIN e pannello sicuro."};
''' + s[b:]
# 3. the accent palette drawing -> the guide mock-ups
a = s.index('        else if (wizard_step_ == 3)\n        {\n            // v7.25: i colori reali della tabella unica, due file da 8')
b = s.index('        ui::paragraph(list, fonts.regular,\n                      T(kBodyEn[wizard_step_], kBodyIt[wizard_step_]),', a)
s = s[:a] + '''        else if (wizard_step_ >= 3)
            wiz_preview(list, {card.x + 650, card.y + 100, 500, 330}); // v9.02: the guide's mock-up
''' + s[b:]
s = rep(s, '''                      card.x + 80, card.y + (wizard_step_ == 3 ? 312 : wizard_step_ <= 3 ? 290 : 150),
                      24, card.w - 160, 34, kWhite.with_alpha(0.85f), wizard_step_ == 3 ? 4 : 6);''', '''                      wizard_step_ >= 3 ? card.x + 60 : card.x + 80, wizard_step_ >= 3 ? card.y + 130 : card.y + 290, // v9.02
                      24, wizard_step_ >= 3 ? 560 : card.w - 160, 34, kWhite.with_alpha(0.85f), wizard_step_ >= 3 ? 9 : 4);''')
# 4. the mock-ups
mock = r'''    // v9.02: the controls guide's animated mock-ups (setup steps 3..8)
    void wiz_preview(gfx::DrawList &list, const Rect &r) const
    {
        const ui::Fonts &fonts = context_.fonts;
        const float t = static_cast<float>(clock_);
        const Color acc = page_accent_, dim = kWhite.with_alpha(0.14f);
        list.rounded_rect(r, 18, Color::rgb(0x05070d, 0.9f));
        list.bordered_rect(r, 18, Color::rgb(0x000000, 0.0f), 2, kWhite.with_alpha(0.12f));
        auto pill = [&](float cx, float cy, const char *txt, bool on) {
            const float w = fonts.semibold.measure(txt, 17.0f) + 26.0f;
            list.rounded_rect({cx - w / 2, cy - 15, w, 30}, 15, on ? acc : kWhite.with_alpha(0.1f));
            ui::text(list, fonts.semibold, txt, cx, cy + 6, 17, on ? on_accent() : kWhite.with_alpha(0.8f), gfx::Align::center);
        };
        auto tiles = [&](float y, int focus, int lifted, float lift) {
            for (int i = 0; i < 5; ++i)
            {
                const float x = r.x + 30 + i * 90.0f, yy = y - (i == lifted ? lift : 0.0f);
                const Rect tr{x, yy, 78, 78};
                list.rounded_rect(tr, 14, i == focus ? gfx::mix(Color::rgb(0x0d1220), acc, 0.5f) : Color::rgb(0x111827));
                list.rounded_rect({x + 24, yy + 22, 30, 30}, 8, kWhite.with_alpha(0.8f)); // a white icon
                if (i == focus) list.ring(tr.cx(), tr.cy(), 46, 2.5f, acc);
            }
        };
        const int step = wizard_step_;
        if (step == 3) // the home: sections, tiles, search
        {
            const int sec = static_cast<int>(t / 3.0f) % 2;
            ui::text(list, fonts.semibold, "Games", r.x + 30, r.y + 50, 22, sec == 0 ? kWhite : kWhite.with_alpha(0.4f));
            ui::text(list, fonts.semibold, "Media & tools", r.x + 130, r.y + 50, 22, sec == 1 ? kWhite : kWhite.with_alpha(0.4f));
            list.rounded_rect({sec == 0 ? r.x + 30 : r.x + 130, r.y + 60, sec == 0 ? 64.0f : 140.0f, 4}, 2, acc);
            tiles(r.y + 110, static_cast<int>(t * 1.3f) % 5, -1, 0);
            pill(r.x + 90, r.y + 250, "L1 / R1", true);
            pill(r.x + 250, r.y + 250, T("Cross: open", "Croce: apri"), false);
            pill(r.x + 410, r.y + 250, T("Triangle: search", "Triangolo: cerca"), false);
        }
        else if (step == 4) // the top bar
        {
            const int f = static_cast<int>(t * 1.1f) % 5;
            const float y = r.y + 70;
            for (int i = 0; i < 5; ++i)
            {
                const float cx = r.x + 110 + i * 72.0f;
                list.circle(cx, y, 24, Color::rgb(0x000000, 0.5f));
                if (i == f) list.ring(cx, y, 28, 3, acc);
            }
            const float x0 = r.x + 110;
            list.ring(x0, y - 2, 8, 2.5f, kWhite); list.rounded_rect({x0 - 2, y + 7, 4, 5}, 1, kWhite);            // bell-ish
            list.ring(x0 + 69, y - 3, 8, 2.5f, kWhite); list.line(x0 + 75, y + 3, x0 + 81, y + 9, 3, kWhite);         // search
            list.ring(x0 + 144, y, 9, 4, kWhite);                                                                    // gear
            list.circle(x0 + 216, y - 5, 6, kWhite); list.circle(x0 + 216, y + 12, 9, kWhite.with_alpha(0.9f));      // user
            ui::text(list, fonts.semibold, "12:34", x0 + 288, y + 7, 17, kWhite, gfx::Align::center);               // clock
            static const char *const kNmEn[5] = {"Notifications", "Search", "Settings", "Profile", "Clock: screensaver"};
            static const char *const kNmIt[5] = {"Notifiche", "Ricerca", "Impostazioni", "Profilo", "Orologio: salvaschermo"};
            ui::text(list, fonts.semibold, T(kNmEn[f], kNmIt[f]), r.cx(), r.y + 150, 26, kWhite, gfx::Align::center);
            ui::text(list, fonts.regular, T("Up to the titles, then Right", "Su fino ai titoli, poi Destra"), r.cx(), r.y + 200, 20,
                     kWhite.with_alpha(0.6f), gfx::Align::center);
            tiles(r.y + 230, -1, -1, 0);
        }
        else if (step == 5) // notifications panel
        {
            const float slide = std::clamp((std::fmod(t, 4.0f)) * 1.5f, 0.0f, 1.0f);
            const Rect pnl{r.x + r.w - 230 * slide, r.y + 10, 220, r.h - 20};
            tiles(r.y + 120, 1, -1, 0);
            list.rounded_rect(pnl, 14, Color::rgb(0x0b1020, 0.97f));
            ui::text(list, fonts.regular, T("Volume", "Volume"), pnl.x + 16, pnl.y + 32, 16, kWhite.with_alpha(0.7f));
            list.rounded_rect({pnl.x + 16, pnl.y + 42, 188, 6}, 3, dim); list.rounded_rect({pnl.x + 16, pnl.y + 42, 130, 6}, 3, acc);
            ui::text(list, fonts.regular, T("Brightness", "Luminosita'"), pnl.x + 16, pnl.y + 78, 16, kWhite.with_alpha(0.7f));
            list.rounded_rect({pnl.x + 16, pnl.y + 88, 188, 6}, 3, dim); list.rounded_rect({pnl.x + 16, pnl.y + 88, 160, 6}, 3, acc);
            for (int i = 0; i < 3; ++i)
            {
                const Rect n{pnl.x + 12, pnl.y + 120 + i * 62.0f, 196, 52};
                list.rounded_rect(n, 10, i == 0 ? gfx::mix(Color::rgb(0x111827), acc, 0.35f) : Color::rgb(0x111827));
                list.rounded_rect({n.x + 10, n.y + 14, 100, 8}, 4, kWhite.with_alpha(0.6f));
                list.rounded_rect({n.x + 10, n.y + 30, 150, 6}, 3, kWhite.with_alpha(0.25f));
            }
            pill(r.x + 110, r.y + 290, T("Touchpad", "Touchpad"), true);
        }
        else if (step == 6) // arrange: a tile picked up and moved
        {
            const float ph = std::fmod(t, 3.0f) / 3.0f;
            const int at = 1 + static_cast<int>(ph * 3.0f);
            tiles(r.y + 120, at, at, 18.0f + 6.0f * std::sin(t * 6.0f));
            pill(r.x + 120, r.y + 260, T("Hold Cross", "Tieni Croce"), true);
            pill(r.x + 270, r.y + 260, "L2 / R2", false);
            pill(r.x + 410, r.y + 260, T("Square: hide", "Quadrato: nascondi"), false);
        }
        else if (step == 7) // every page + emulator games
        {
            const Rect pg{r.x + 30, r.y + 30, r.w - 60, 170};
            list.rounded_rect(pg, 12, Color::rgb(0x111827));
            list.rounded_rect({pg.x + 16, pg.y + 16, 160, 12}, 6, kWhite.with_alpha(0.7f));
            for (int i = 0; i < 4; ++i) list.rounded_rect({pg.x + 16, pg.y + 46 + i * 30.0f, pg.w - 32, 20}, 6, i == 1 ? acc.with_alpha(0.5f) : dim);
            const bool hold = std::fmod(t, 2.0f) > 1.0f;
            pill(r.x + 130, r.y + 240, hold ? T("Hold Circle: home", "Tieni Cerchio: home") : T("Circle: back", "Cerchio: indietro"), true);
            pill(r.x + 360, r.y + 240, T("Games: L3 + R3 leave", "Giochi: L3 + R3 esci"), false);
            pill(r.x + 250, r.y + 290, T("Emulator menu: touchpad", "Menu emulatore: touchpad"), false);
        }
        else // step 8: the web panel on a phone
        {
            const Rect ph{r.cx() - 80, r.y + 14, 160, 270};
            list.rounded_rect(ph, 22, Color::rgb(0x111827));
            list.bordered_rect(ph, 22, Color::rgb(0x000000, 0.0f), 3, kWhite.with_alpha(0.3f));
            list.rounded_rect({ph.x + 12, ph.y + 30, ph.w - 24, 24}, 8, dim);
            for (int i = 0; i < 4; ++i)
                list.rounded_rect({ph.x + 12 + (i % 2) * 70.0f, ph.y + 70 + (i / 2) * 80.0f, 62, 70}, 10, i == static_cast<int>(t) % 4 ? acc : dim);
            const char *u = pp_webui_url();
            ui::text(list, fonts.semibold, u && u[0] ? u : "http://<PS5>:2124", r.cx(), r.y + r.h - 8, 20, acc, gfx::Align::center);
        }
    }
'''
s = rep(s, '    void draw_wizard(gfx::DrawList &list) const\n', mock + '    void draw_wizard(gfx::DrawList &list) const\n')
save('src/concepts/psplay.cpp', s)
print('patch_v902_a_wizard: ok')
