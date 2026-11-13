# v7.95 (c): hint del pannello notifiche con icone dei tasti (invece del testo)
# Prima erano scritti "Su/Giù: scegli · Croce: apri...". Ora una riga di icone reali dei tasti
# con la loro etichetta, inclusa l'eliminazione (Quadrato) e la pulizia (Options), uguale in
# italiano e inglese. Corregge anche l'hint inglese che non mostrava la cancellazione.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        ui::text(list, fonts.regular,
                 n ? T("Up/Down: choose  \\xC2\\xB7  Cross: open  \\xC2\\xB7  Circle/Touchpad: close",
                       "Su/Giù: scegli  \\xC2\\xB7  Croce: apri  \\xC2\\xB7  Quadrato: cancella  \\xC2\\xB7  Options: pulisci  \\xC2\\xB7  Cerchio: chiudi")
                   : T("Square: dismiss  \\xC2\\xB7  Options: clear inactive  \\xC2\\xB7  Circle/Touchpad: close",
                       "Quadrato: cancella  \\xC2\\xB7  Options: pulisci  \\xC2\\xB7  Cerchio/Touchpad: chiudi"),
                 panel.cx(), panel.y + panel.h - 30, 19, kWhite.with_alpha(0.45f), gfx::Align::center);''',
        '''        // v7.95: riga di icone dei tasti (invece del testo)
        {
            struct Hb { ui::Button b; const char *en, *it; };
            Hb hbs[6]; int hn = 0;
            if (n)
            {
                hbs[hn++] = {ui::Button::dpad, "Choose", "Scegli"};
                hbs[hn++] = {ui::Button::cross, "Open", "Apri"};
                hbs[hn++] = {ui::Button::square, "Dismiss", "Cancella"};
                hbs[hn++] = {ui::Button::options, "Clear", "Pulisci"};
                hbs[hn++] = {ui::Button::circle, "Close", "Chiudi"};
            }
            else
            {
                hbs[hn++] = {ui::Button::options, "Clear inactive", "Pulisci inattive"};
                hbs[hn++] = {ui::Button::circle, "Close", "Chiudi"};
            }
            // misura e centra
            float tw = 0.0f;
            for (int i = 0; i < hn; ++i)
                tw += 34.0f + fonts.regular.measure(T(hbs[i].en, hbs[i].it), 18) + 26.0f;
            float hx = panel.cx() - tw * 0.5f;
            const float hy = panel.y + panel.h - 30;
            for (int i = 0; i < hn; ++i)
            {
                ui::draw_button(list, fonts, ui::GlyphStyle::light(), hbs[i].b, hx + 12, hy - 6, 22);
                hx += 34.0f;
                const char *lb = T(hbs[i].en, hbs[i].it);
                ui::text(list, fonts.regular, lb, hx, hy, 18, kWhite.with_alpha(0.55f));
                hx += fonts.regular.measure(lb, 18) + 26.0f;
            }
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v795_c_notif_hints: ok')
