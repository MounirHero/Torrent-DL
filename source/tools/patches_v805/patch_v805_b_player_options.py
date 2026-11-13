# v8.05 (b): menu Options del player - piu' opzioni video/audio, scorrevole
# Nuove voci: Intensita' upscaling, Mappatura toni HDR, Traccia audio, Traccia sottotitoli
# interna, Salta intro, Riprendi riproduzione. Ordine raggruppato (video, audio, sottotitoli,
# altro); il pannello mostra 12 righe e scorre con una barra laterale quando sono di piu'.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')

ORDER = '{0, 13, 1, 12, 14, 7, 8, 9, 10, 2, 15, 3, 16, 5, 6, 4, 17, 18, 11}'
# stato
s = rep(s, '    int vopt_sel_ = 0, speed_idx_ = 2, sub_size_ = 1;',
        '    int vopt_sel_ = 0, speed_idx_ = 2, sub_size_ = 1;\n'
        '    int vopt_top_ = 0; // v8.05: prima riga visibile del menu Options\n'
        '    static constexpr int kVoptN = 19, kVoptVis = 12;\n'
        '    static constexpr int kVoptOrder[kVoptN] = ' + ORDER + ';\n'
        '    static int vopt_pos(int id) { for (int i = 0; i < kVoptN; ++i) if (kVoptOrder[i] == id) return i; return 0; }\n'
        '    void vprefs_save()\n'
        '    {\n'
        '        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/extras.cfg"), "wb"))\n'
        '        {\n'
        '            std::fprintf(f, "%d %d %d %d %d %d %d\\n", aspect_, skip_intro_, hdr_tone_,\n'
        '                         resume_pb_, confirm_exit_, autoupdate_, debug_overlay_);\n'
        '            std::fclose(f);\n'
        '        }\n'
        '    }')

# navigazione nell'ordine raggruppato + scorrimento
s = rep(s, '''                if (input.nav == Direction::up)
                {
                    vopt_sel_ = (vopt_sel_ + 12) % 13;
                    feedback.play(audio::Cue::focus, 0.9f);
                }
                else if (input.nav == Direction::down)
                {
                    vopt_sel_ = (vopt_sel_ + 1) % 13;
                    feedback.play(audio::Cue::focus, 0.9f);
                }''', '''                if (input.nav == Direction::up || input.nav == Direction::down)
                {
                    const int p = (vopt_pos(vopt_sel_) + (input.nav == Direction::down ? 1 : kVoptN - 1)) % kVoptN;
                    vopt_sel_ = kVoptOrder[p];
                    if (p < vopt_top_) vopt_top_ = p;
                    else if (p >= vopt_top_ + kVoptVis) vopt_top_ = p - kVoptVis + 1;
                    feedback.play(audio::Cue::focus, 0.9f);
                }''')
# nuove azioni
s = rep(s, '''                    case 11:
                        vopt_open_ = false;
                        pip_ = !pip_;''', '''                    case 13: // v8.05: intensita' upscaling
                        fsr_sharp_ = std::clamp(fsr_sharp_ + delta, 0, 3);
                        vfx_save();
                        break;
                    case 14: // mappatura toni HDR
                        hdr_tone_ = !hdr_tone_;
                        vprefs_save();
                        break;
                    case 15: // traccia audio
                    {
                        const auto at = video_.audio_tracks();
                        if (at.size() > 1)
                        {
                            int cur = 0;
                            for (std::size_t k = 0; k < at.size(); ++k)
                                if (at[k].index == video_.audio_track()) cur = static_cast<int>(k);
                            cur = (cur + delta + static_cast<int>(at.size())) % static_cast<int>(at.size());
                            video_.select_audio(at[static_cast<std::size_t>(cur)].index);
                        }
                        break;
                    }
                    case 16: // traccia sottotitoli interna (-1 = nessuna)
                    {
                        const auto st = video_.subtitle_tracks();
                        const int n = static_cast<int>(st.size()) + 1;
                        int cur = 0;
                        for (std::size_t k = 0; k < st.size(); ++k)
                            if (st[k].index == video_.subtitle_track()) cur = static_cast<int>(k) + 1;
                        cur = (cur + delta + n) % n;
                        video_.select_subtitle(cur == 0 ? -1 : st[static_cast<std::size_t>(cur - 1)].index);
                        break;
                    }
                    case 17:
                        skip_intro_ = !skip_intro_;
                        vprefs_save();
                        break;
                    case 18:
                        resume_pb_ = !resume_pb_;
                        vprefs_save();
                        break;
                    case 11:
                        vopt_open_ = false;
                        pip_ = !pip_;''')

# disegno: valori ed etichette estesi, righe visibili + barra di scorrimento
s = rep(s, '        char val[13][48];', '        char val[kVoptN][48];')
s = rep(s, '''        std::snprintf(val[11], 48, "%s", pip_ ? "ON" : "OFF");''', '''        std::snprintf(val[11], 48, "%s", pip_ ? "ON" : "OFF");
        { // v8.05
            static const char *const kS[] = {"Soft", "Normal", "Sharp", "Ultra"};
            std::snprintf(val[13], 48, "%s", kS[std::clamp(fsr_sharp_, 0, 3)]);
            std::snprintf(val[14], 48, "%s", hdr_tone_ ? "ON" : "OFF");
            const auto at = video_.audio_tracks();
            std::snprintf(val[15], 48, "%s", at.empty() ? "-" : "?");
            for (const auto &t : at)
                if (t.index == video_.audio_track())
                    std::snprintf(val[15], 48, "%s%s%s", t.lang.empty() ? "#" : t.lang.c_str(),
                                  t.title.empty() ? "" : " ", t.title.substr(0, 18).c_str());
            const auto st = video_.subtitle_tracks();
            std::snprintf(val[16], 48, "%s", st.empty() ? "-" : T("Off", "Spenti"));
            for (const auto &t : st)
                if (t.index == video_.subtitle_track())
                    std::snprintf(val[16], 48, "%s%s%s", t.lang.empty() ? "#" : t.lang.c_str(),
                                  t.title.empty() ? "" : " ", t.title.substr(0, 18).c_str());
            std::snprintf(val[17], 48, "%s", skip_intro_ ? "ON" : "OFF");
            std::snprintf(val[18], 48, "%s", resume_pb_ ? "ON" : "OFF");
        }''')
s = rep(s, '''        const char *labels[13] = {T("Upscaling", "Upscaling"),''', '''        const char *labels[kVoptN] = {T("Upscaling", "Upscaling"),''')
s = rep(s, '''                                  T("Look", "Look")};
        float y = panel.y + 100;
        for (int i = 0; i < 13; ++i)
        {
            const Rect row{panel.x + 24, y, panel.w - 48, 44};''', '''                                  T("Look", "Look"),
                                  T("Upscaling strength", "Intensità upscaling"),
                                  T("HDR tone mapping", "Mappatura toni HDR"),
                                  T("Audio track", "Traccia audio"),
                                  T("Subtitle track", "Traccia sottotitoli"),
                                  T("Skip intro", "Salta intro"),
                                  T("Resume playback", "Riprendi riproduzione")};
        float y = panel.y + 100;
        for (int pi = vopt_top_; pi < kVoptN && pi < vopt_top_ + kVoptVis; ++pi)
        {
            const int i = kVoptOrder[pi]; // v8.05: ordine raggruppato e scorrevole
            const Rect row{panel.x + 24, y, panel.w - 48, 44};''')
s = rep(s, '''        draw_hint_line(list, fonts.regular, T("Options/O: close  \\xC2\\xB7  Left/Right: change",''', '''        if (kVoptN > kVoptVis) // barra di scorrimento
        {
            const float th = 600.0f, tx = panel.x + panel.w - 12;
            list.rounded_rect({tx, panel.y + 100, 4, th}, 2, kWhite.with_alpha(0.1f));
            const float kh = th * kVoptVis / kVoptN, ky = panel.y + 100 + (th - kh) * vopt_top_ / (kVoptN - kVoptVis);
            list.rounded_rect({tx, ky, 4, kh}, 2, page_accent_.with_alpha(0.8f));
        }
        draw_hint_line(list, fonts.regular, T("Options/O: close  \\xC2\\xB7  Up/Down: choose  \\xC2\\xB7  Left/Right: change",''')
save('src/concepts/psplay.cpp', s)
print('patch_v805_b_player_options: ok')
