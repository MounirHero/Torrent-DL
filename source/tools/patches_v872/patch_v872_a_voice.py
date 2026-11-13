# v8.72 (a): voice commands. Settings > General > Accessibility > "Voice commands (hold L3)". Hold L3 (alone, at least
# 0.35 s) and speak; on release Whisper (already in the app, smallest model in /data/ps_play/whisper) recognises the
# phrase in the app language. The microphone comes from libSceAudioIn loaded at run time (no new imports); the input
# type that works with the DualSense is not documented, so the known ones are tried and each attempt is logged (tag voice).
# Commands (English and Italian): open a page (music, games, settings, shop, streaming, iptv, emulators, news, downloads,
# torrent, gallery, files, pc), home, back, and for music pause / play / next / previous / volume up / volume down.
# Off on the video player, the emulator and the developer page (L3 has other uses there).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copyfile(os.path.join(HERE, 'files', 'voice.hpp'), os.path.join(ROOT, 'src/psplay/voice.hpp'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/whisper_subs.hpp"''', '''#include "psplay/whisper_subs.hpp"
#include "psplay/voice.hpp"          // v8.72: voice commands''')
s = rep(s, '''            {T("Preferred mirror", "Mirror preferito"), &mirror_pref_, 0, 6, nullptr},                          // v8.70''', '''            {T("Preferred mirror", "Mirror preferito"), &mirror_pref_, 0, 6, nullptr},                          // v8.70
            {T("Voice commands (hold L3)", "Comandi vocali (tieni L3)"), &tool_row_, 0, 0, kJbNames},          // v8.72''')
s = rep(s, '''        {81, 76, 8, 18, -1},                // 101 Accessibility (16 Swap X/O stays hidden: removed in v7.74)''', '''        {81, 87, 76, 8, 18, -1},            // 101 Accessibility (v8.72: + voice commands; 16 Swap X/O stays hidden)''')
s = rep(s, '''        Row rows[87]; // v8.10..v8.69 + v8.70: download folder, preferred mirror''', '''        Row rows[88]; // v8.10..v8.70 + v8.72: voice commands''')
s = rep(s, '''        std::snprintf(rows[83].value, 32, "%s", kOnOff[ws_on_ ? 1 : 0]);''', '''        std::snprintf(rows[83].value, 32, "%s", kOnOff[ws_on_ ? 1 : 0]);
        rows[87] = {T("Voice commands (hold L3)", "Comandi vocali (tieni L3)"), ""}; // v8.72 (ON/OFF pill)
        std::snprintf(rows[87].value, 32, "%s", kOnOff[voice_on_ ? 1 : 0]);''')
s = rep(s, '''            else if (settings_sel_ == 83) ws_toggle(feedback);         // v8.61: Whisper subtitles''', '''            else if (settings_sel_ == 83) ws_toggle(feedback);         // v8.61: Whisper subtitles
            else if (settings_sel_ == 87)                               // v8.72: voice commands
            {
                voice_on_ = !voice_on_;
                if (FILE *vf = std::fopen(psplay::dp("/data/ps_play/config/voice.txt"), "wb")) { std::fprintf(vf, "%d\\n", voice_on_); std::fclose(vf); }
                store_note_ = voice_on_ ? T("Voice commands on: hold L3 and speak, e.g. \\"open music\\"", "Comandi vocali attivi: tieni L3 e parla, es. \\"apri musica\\"")
                                        : T("Voice commands off", "Comandi vocali spenti");
                feedback.play(audio::Cue::toggle, 0.85f);
            }''')
s = rep(s, '''            if (FILE *mf = std::fopen(psplay::dp("/data/ps_play/config/mirror_pref.txt"), "rb")) // v8.70''', '''            if (FILE *vf = std::fopen(psplay::dp("/data/ps_play/config/voice.txt"), "rb")) // v8.72
            { int v = 0; if (std::fscanf(vf, "%d", &v) == 1) voice_on_ = v != 0; std::fclose(vf); }
            if (FILE *mf = std::fopen(psplay::dp("/data/ps_play/config/mirror_pref.txt"), "rb")) // v8.70''')
s = rep(s, '''            if (input.is_pressed(Action::touch) && page_ != Page::video && page_ != Page::emuplay && !kbd_open_)''', '''            voice_update(input, feedback); // v8.72: hold L3 to speak
            if (input.is_pressed(Action::touch) && page_ != Page::video && page_ != Page::emuplay && !kbd_open_)''')
s = rep(s, '''        draw_saver(frame.overlay); // v8.21: photo screensaver (above everything)''', '''        draw_saver(frame.overlay); // v8.21: photo screensaver (above everything)
        draw_voice(frame.overlay); // v8.72: "Listening..." while L3 is held''')
impl = r'''    // ================= v8.72: voice commands =================
    int voice_on_ = 0;
    double voice_hold_ = 0;
    bool voice_rec_ = false;
    void voice_update(const InputFrame &input, app::Feedback &feedback)
    {
        std::string heard, err;
        if (psplay::Voice::get().take(heard, err))
        {
            if (!err.empty()) store_note_ = std::string(T("Voice: ", "Voce: ")) + err;
            else voice_do(heard, feedback);
        }
        if (!voice_on_ || kbd_open_ || page_ == Page::video || page_ == Page::emuplay || page_ == Page::devtools) { voice_hold_ = 0; return; }
        const bool held = input.is_held(Action::l3) && !input.is_held(Action::r3);
        if (held)
        {
            voice_hold_ += 1.0 / 60.0;
            if (!voice_rec_ && voice_hold_ > 0.35)
            {
                if (psplay::Voice::get().begin()) { voice_rec_ = true; feedback.play(audio::Cue::modal_open, 0.7f); }
                else { store_note_ = std::string(T("Voice: ", "Voce: ")) + psplay::Voice::get().error(); voice_hold_ = -1e9; }
            }
        }
        else
        {
            if (voice_rec_) { psplay::Voice::get().end(lang_ == 1 ? "it" : "en"); voice_rec_ = false; feedback.play(audio::Cue::modal_close, 0.7f); }
            voice_hold_ = 0;
        }
    }
    void voice_do(const std::string &raw, app::Feedback &feedback)
    {
        std::string t = " ";
        for (const char c : raw) t += (static_cast<unsigned char>(c) >= 0x80 || std::isalnum(static_cast<unsigned char>(c))) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : ' ';
        t += " ";
        auto has = [&](std::initializer_list<const char *> ws) { for (const char *w : ws) if (t.find(std::string(" ") + w + " ") != std::string::npos) return true; return false; };
        std::string done;
        const bool music = bgm_on_;
        if (music && has({"pause", "pausa", "stop", "ferma"})) { video_.set_paused(true); done = T("paused", "in pausa"); }
        else if (music && has({"play", "resume", "riproduci", "continua", "riprendi"})) { video_.set_paused(false); done = T("playing", "in riproduzione"); }
        else if (music && has({"next", "skip", "successivo", "prossimo", "avanti"})) { bgm_skip(1, &feedback); done = T("next song", "brano successivo"); }
        else if (music && has({"previous", "precedente"})) { bgm_skip(-1, &feedback); done = T("previous song", "brano precedente"); }
        else if (has({"louder", "alza"}) || (has({"volume"}) && has({"up", "su", "più", "piu"}))) { int &mv = context_.settings.music_volume; mv = std::min(10, mv + 2); context_.settings_changed = true; done = "volume " + std::to_string(mv); }
        else if (has({"quieter", "abbassa"}) || (has({"volume"}) && has({"down", "giù", "giu", "meno"}))) { int &mv = context_.settings.music_volume; mv = std::max(0, mv - 2); context_.settings_changed = true; done = "volume " + std::to_string(mv); }
        else if (has({"home", "casa", "inizio"})) { if (page_ != Page::home) close_page(feedback); done = "home"; }
        else if (has({"back", "indietro"})) { if (page_ != Page::home) close_page(feedback); done = T("back", "indietro"); }
        else
        {
            struct P { std::initializer_list<const char *> w; Page p; const char *n; };
            const P pages[] = {{{"music", "musica", "songs", "canzoni"}, Page::music, "Music"},
                               {{"games", "giochi", "gioco", "game"}, Page::games, "Games"},
                               {{"settings", "impostazioni", "opzioni"}, Page::settings, "Settings"},
                               {{"shop", "store", "negozio"}, Page::shop, "Shop"},
                               {{"streaming", "film", "movies", "serie"}, Page::streaming, "Streaming"},
                               {{"iptv", "tv", "canali", "channels"}, Page::iptv, "IPTV"},
                               {{"emulators", "emulator", "emulatori", "emulatore", "retro"}, Page::emulators, "Emulators"},
                               {{"news", "notizie"}, Page::news, "Jailbreak News"},
                               {{"downloads", "download"}, Page::downloads, "Downloads"},
                               {{"torrent", "torrents"}, Page::torrent, "Torrent"},
                               {{"gallery", "galleria", "photos", "foto"}, Page::gallery, "Gallery"},
                               {{"files", "file", "manager"}, Page::files, "File manager"},
                               {{"pc", "computer", "wine", "moonlight"}, Page::winepc, "PC"}};
            for (const P &p : pages)
                if (has(p.w)) { open_page(p.p, feedback); done = p.n; break; }
        }
        std::string trimmed = raw;
        while (!trimmed.empty() && trimmed.front() == ' ') trimmed.erase(0, 1);
        store_note_ = std::string(T("Heard: \"", "Ho sentito: \"")) + trimmed + "\"" + (done.empty() ? std::string(T("  \xC2\xB7  no command recognised", "  \xC2\xB7  nessun comando riconosciuto")) : "  \xE2\x86\x92  " + done);
        PPL_I("voice", "command \"%s\" -> %s", trimmed.c_str(), done.empty() ? "-" : done.c_str());
        if (done.empty()) feedback.play(audio::Cue::error, 0.6f);
    }
    void draw_voice(gfx::DrawList &list) const
    {
        const bool rec = psplay::Voice::get().recording(), busy = psplay::Voice::get().busy();
        if (!rec && !busy) return;
        const ui::Fonts &fonts = context_.fonts;
        const Rect r{960 - 260, 900, 520, 92};
        list.shadow({r.x, r.y + 10, r.w, r.h}, 46, 30, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(r, 46, Color::rgb(0x0b0e17, 0.95f));
        list.bordered_rect(r, 46, Color::rgb(0x000000, 0.0f), 2, page_accent_);
        const float lv = rec ? psplay::Voice::get().level() : 0.0f;
        list.circle(r.x + 52, r.cy(), 22 + 10 * lv, rec ? Color::rgb(0xe74c3c) : page_accent_);
        list.rounded_rect({r.x + 45, r.cy() - 13, 14, 20}, 7, kWhite); // microphone
        list.rounded_rect({r.x + 51, r.cy() + 7, 2, 8}, 1, kWhite);
        ui::text(list, fonts.semibold, rec ? T("Listening... release L3", "In ascolto... rilascia L3") : T("Understanding...", "Capisco..."),
                 r.x + 100, r.cy() + 9, 26, kWhite);
    }
'''
s = rep(s, '    // ================= v8.71: copy from the console to a PC share =================', impl + '    // ================= v8.71: copy from the console to a PC share =================')
save('src/concepts/psplay.cpp', s)
print('patch_v872_a_voice: ok')
