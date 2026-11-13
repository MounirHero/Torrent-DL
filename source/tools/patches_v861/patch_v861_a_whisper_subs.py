# v8.61 (a): subtitles from a video's audio with Whisper (idea 73)
#  - third_party/prebuilt/libwhisper.a (tools/libbuild/build_whisper.sh: whisper.cpp + ggml CPU, AVX2/FMA/F16C, 27
#    objects incl. backend-meta, tiled matmul, aneforge stub, no-dlopen backend loader) + headers in src/whisper/.
#  - src/psplay/whisper_subs.hpp: transcribes ahead of playback in 30 s blocks; language detected once.
#  - Settings > Video & subs > Subtitles from audio (Whisper) (setting 83, ON/OFF). When a video without its
#    own subtitles plays, the generated ones show in the normal subtitle style (delay and translation apply).
#    Needs a model in /data/ps_play/whisper (ggml-base.bin). Not for live TV.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
F = os.path.join(HERE, 'files')
shutil.copyfile(os.path.join(F, 'libwhisper.a'), os.path.join(ROOT, 'third_party/prebuilt/libwhisper.a'))
t = os.path.join(ROOT, 'src/whisper')
if os.path.exists(t): shutil.rmtree(t)
shutil.copytree(os.path.join(F, 'whisper'), t)
shutil.copyfile(os.path.join(F, 'whisper_subs.hpp'), os.path.join(ROOT, 'src/psplay/whisper_subs.hpp'))
# whisper.cpp pulls libc++'s locale.cpp (std::regex, streams), which calls C-locale functions the PS5 libc lacks
shutil.copyfile(os.path.join(F, 'pp_locale_shims.c'), os.path.join(ROOT, 'src/ppcore/pp_locale_shims.c'))
m = load('Makefile')
m = rep(m, '''third_party/prebuilt/libmoonlight.a \\''', '''third_party/prebuilt/libmoonlight.a third_party/prebuilt/libwhisper.a \\''')
save('Makefile', m)
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/moonlight_stream.hpp" // v8.60: Moonlight streaming', '#include "psplay/moonlight_stream.hpp" // v8.60: Moonlight streaming\n#include "psplay/whisper_subs.hpp"   // v8.61: subtitles from audio')
s = rep(s, '''            {T("Moonlight (PC games)", "Moonlight (giochi del PC)"), &tool_row_, 0, 0, kJbNames},         // v8.59''',
        '''            {T("Moonlight (PC games)", "Moonlight (giochi del PC)"), &tool_row_, 0, 0, kJbNames},         // v8.59
            {T("Subtitles from audio (Whisper)", "Sottotitoli dall'audio (Whisper)"), &tool_row_, 0, 0, kJbNames}, // v8.61''')
s = rep(s, '''            {7, 12, 14, 46, 53, 47, 48, 15, 13, 9, 10, 11, -1}, // video & subs''', '''            {7, 12, 14, 46, 53, 47, 48, 15, 13, 9, 10, 11, 83, -1}, // video & subs (v8.61: + Whisper)''')
s = rep(s, '''        Row rows[83]; // v8.10..v8.58 + v8.59: Moonlight''', '''        Row rows[84]; // v8.10..v8.59 + v8.61: Whisper subtitles''')
s = rep(s, '''        rows[82] = {T("Moonlight (PC games)", "Moonlight (giochi del PC)"), ""}; // v8.59''', '''        rows[83] = {T("Subtitles from audio (Whisper)", "Sottotitoli dall'audio (Whisper)"), ""}; // v8.61 (ON/OFF pill)
        std::snprintf(rows[83].value, 32, "%s", kOnOff[ws_on_ ? 1 : 0]);
        rows[82] = {T("Moonlight (PC games)", "Moonlight (giochi del PC)"), ""}; // v8.59''')
s = rep(s, '''            else if (settings_sel_ == 82) ml_open(feedback);           // v8.59: Moonlight''', '''            else if (settings_sel_ == 83) ws_toggle(feedback);         // v8.61: Whisper subtitles
            else if (settings_sel_ == 82) ml_open(feedback);           // v8.59: Moonlight''')
s = rep(s, '''            if (FILE *rf = std::fopen(psplay::dp("/data/ps_play/config/screenreader.txt"), "rb")) // v8.58''', '''            if (FILE *wf = std::fopen(psplay::dp("/data/ps_play/config/whisper_subs.txt"), "rb")) // v8.61
            { int v = 0; if (std::fscanf(wf, "%d", &v) == 1) ws_on_ = v != 0; std::fclose(wf); }
            if (FILE *rf = std::fopen(psplay::dp("/data/ps_play/config/screenreader.txt"), "rb")) // v8.58''')
s = rep(s, '''        sr_tick();           // v8.58: screen reader''', '''        sr_tick();           // v8.58: screen reader
        ws_tick();           // v8.61: Whisper subtitles''')
impl = r'''    // ================= v8.61: subtitles from audio (Whisper) =================
    psplay::WhisperSubs ws_{psplay::dp("/data/ps_play/whisper")};
    bool ws_on_ = false;
    std::string ws_status_shown_;
    void ws_toggle(app::Feedback &feedback)
    {
        ws_on_ = !ws_on_;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/whisper_subs.txt"), "wb")) { std::fprintf(f, "%d\n", ws_on_ ? 1 : 0); std::fclose(f); }
        if (ws_on_ && ws_.model_path().empty())
        {
            ::mkdir(psplay::dp("/data/ps_play/whisper"), 0777);
            store_note_ = T("Copy a Whisper model (ggml-base.bin) into /data/ps_play/whisper", "Copia un modello Whisper (ggml-base.bin) in /data/ps_play/whisper");
        }
        if (!ws_on_) ws_.stop();
        feedback.play(audio::Cue::toggle, 0.85f);
    }
    void ws_tick()
    {
        if (!ws_on_) return;
        const bool live = video_.duration() <= 0.0;
        if (!video_.active() || media_path_.empty() || live)
        {
            if (!ws_.media().empty()) ws_.stop();
            return;
        }
        const double t = video_.position();
        if (ws_.media() != media_path_ || ws_.out_of_range(t))
        {
            if (ws_.model_path().empty()) return;
            ws_.start(media_path_, t);
            PPL_I("whisper", "start %s at %.0f s", media_path_.c_str(), t);
        }
        ws_.set_position(t);
        const std::string st = ws_.status();
        if (st != ws_status_shown_)
        {
            ws_status_shown_ = st;
            if (st == "working") store_note_ = T("Subtitles from audio: preparing...", "Sottotitoli dall'audio: in preparazione...");
            else if (st == "no audio track" || st == "cannot read the audio" || st == "model not loaded" || st == "audio conversion failed")
                store_note_ = std::string(T("Subtitles from audio: ", "Sottotitoli dall'audio: ")) + st;
            PPL_I("whisper", "%s", st.c_str());
        }
    }
'''
s = rep(s, '    // ================= v8.60: Moonlight streaming =================', impl + '    // ================= v8.60: Moonlight streaming =================')
s = rep(s, '''        PP_TRACE("PsPlay::draw_subtitles"); // v8.30: flight recorder
        if (!subtitles_)
            return;''', '''        PP_TRACE("PsPlay::draw_subtitles"); // v8.30: flight recorder
        if (!subtitles_ && !ws_on_) // v8.61: Whisper subtitles show even with the subtitle track off
            return;''')
s = rep(s, '''                    text = c.text;
                    break;
                }
        if (text.empty())
            return;''', '''                    text = c.text;
                    break;
                }
        if (text.empty() && ws_on_ && video_.active()) // v8.61: generated from the audio
            text = ws_.text_at(video_.position() - sub_delay_);
        if (text.empty())
            return;''')
save('src/concepts/psplay.cpp', s)
print('patch_v861_a_whisper_subs: ok')
