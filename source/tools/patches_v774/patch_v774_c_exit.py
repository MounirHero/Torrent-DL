# v7.74 (c): uscita dall'app dalla home
# "Conferma uscita" veniva salvata ma non era usata da nessuna parte, e dalla home non si
# poteva chiudere l'app. Ora Cerchio sulla home:
#   - con "Conferma uscita" attiva: finestra "Chiudere PS Play?" (Croce si', Cerchio no)
#   - spenta: chiusura immediata
# La chiusura passa dal ciclo principale (chiude il controller, poi sys::quit(), cioe' la
# richiesta di uscita al sistema). Poiche' finora l'opzione non faceva nulla ed era quasi
# certamente su "no", con la v7.74 viene attivata una volta (file config/v774_exit.txt):
# altrimenti un Cerchio premuto per abitudine chiuderebbe l'app di colpo.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

h = load('src/platform/ps5/system.hpp')
h = rep(h, '''[[noreturn]] void quit();
''', '''[[noreturn]] void quit();

// v7.74 (PS Play): l'app chiede la chiusura; il ciclo principale la esegue (chiude il
// controller, poi quit()). Si puo' chiamare da qualsiasi punto dell'interfaccia.
inline std::atomic<bool> &quit_request()
{
    static std::atomic<bool> flag{false};
    return flag;
}
''')
if '#include <atomic>' not in h:
    h = h.replace('#pragma once\n', '#pragma once\n\n#include <atomic>\n', 1)
assert '#include <atomic>' in h
save('src/platform/ps5/system.hpp', h)

m = load('src/main.cpp')
m = rep(m, '''            if (quit_requested || collect_wait > kCollectSeconds)
            {
                sys::log("[HUI] closing: %s",
                         quit_requested ? "quit requested" : "tour evidence window over");''', '''            if (sys::quit_request().load()) // v7.74: chiusura chiesta dall'app (home)
                quit_requested = true;
            if (quit_requested || collect_wait > kCollectSeconds)
            {
                sys::log("[HUI] closing: %s",
                         quit_requested ? "quit requested" : "tour evidence window over");''')
save('src/main.cpp', m)

s = load('src/concepts/psplay.cpp')
if '#include "platform/ps5/system.hpp"' not in s:
    first_inc = s.index('#include "')
    s = s[:first_inc] + '#include "platform/ps5/system.hpp"\n' + s[first_inc:]
# migrazione una tantum: conferma attiva
s = rep(s, '''    void update_home(const InputFrame &input, app::Feedback &feedback)
    {''', '''    // ---- v7.74: uscita dall'app ----
    bool exit_ask_ = false, exit_going_ = false, exit_migrated_ = false;
    void exit_migrate()
    {
        if (exit_migrated_)
            return;
        exit_migrated_ = true;
        const char *mark = psplay::dp("/data/ps_play/config/v774_exit.txt");
        if (FILE *f = std::fopen(mark, "rb"))
        {
            std::fclose(f);
            return;
        }
        confirm_exit_ = 1; // prima l'opzione non faceva nulla: si parte dalla scelta prudente
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/extras.cfg"), "wb")) // salvata subito
        {
            std::fprintf(f, "%d %d %d %d %d %d %d\\n", aspect_, skip_intro_, hdr_tone_, resume_pb_, confirm_exit_,
                         autoupdate_, debug_overlay_);
            std::fclose(f);
        }
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(mark, "wb"))
        {
            std::fputs("1\\n", f);
            std::fclose(f);
        }
    }
    void exit_now()
    {
        exit_going_ = true;
        psplay::plog("app", "chiusura richiesta dalla home");
        hui::sys::quit_request().store(true);
    }
    void draw_exit_overlay(app::Frame &frame) const
    {
        if (!exit_ask_ && !exit_going_)
            return;
        ui::Canvas c{frame.overlay, context_.fonts, frame.glass_texture, clock_};
        gfx::DrawList &list = c.list;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.7f));
        const Rect card{660, 380, 600, 300};
        list.rounded_rect(card, 28, Color::rgb(0x111318, 0.98f));
        list.bordered_rect(card, 28, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.18f));
        ui::text(list, fonts.display, exit_going_ ? T("Closing...", "Chiusura...") : T("Close PS Play?", "Chiudere PS Play?"),
                 card.cx(), card.y + 100, 40, kWhite, gfx::Align::center);
        if (!exit_going_)
        {
            const Rect yes{card.x + 60, card.y + 180, 230, 64}, no{card.x + 310, card.y + 180, 230, 64};
            list.rounded_rect(yes, 32, Color::rgb(0xf5f6f8));
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::cross, yes.x + 40, yes.cy(), 26);
            ui::text(list, fonts.semibold, T("Close", "Chiudi"), yes.x + 80, yes.cy() + 9, 24, Color::rgb(0x0b0d16));
            list.rounded_rect(no, 32, kWhite.with_alpha(0.1f));
            ui::draw_button(list, fonts, ui::GlyphStyle::dark(), ui::Button::circle, no.x + 40, no.cy(), 26);
            ui::text(list, fonts.semibold, T("Stay", "Resta"), no.x + 80, no.cy() + 9, 24, kWhite);
        }
    }

    void update_home(const InputFrame &input, app::Feedback &feedback)
    {
        exit_migrate();
        if (exit_going_)
            return;
        if (exit_ask_) // v7.74: finestra di uscita
        {
            if (input.is_pressed(Action::confirm))
                exit_now();
            else if (input.is_pressed(Action::back))
            {
                exit_ask_ = false;
                page_ate_back_ = true;
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }''')
s = rep(s, '''        msg_pick(); // v7.42: avviso nuovo da mostrare?''', '''        msg_pick(); // v7.42: avviso nuovo da mostrare?
        if (input.is_pressed(Action::back) && !page_ate_back_) // v7.74: Cerchio sulla home = uscita
        {
            if (confirm_exit_)
            {
                exit_ask_ = true;
                feedback.play(audio::Cue::open, 0.8f);
            }
            else
                exit_now();
            return;
        }''')
s = rep(s, '''        draw_aux_overlay(frame);    // v7.14: menu e conferme di galleria e PKG''',
        '''        draw_aux_overlay(frame);    // v7.14: menu e conferme di galleria e PKG
        draw_exit_overlay(frame);   // v7.74: uscita dall'app''')
save('src/concepts/psplay.cpp', s)
print('patch_v774_c_exit: ok')
