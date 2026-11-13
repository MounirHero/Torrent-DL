# v8.55 (a): "What's this song?" (idea 84) - Chromaprint + AcoustID
#  - libchromaprint.a built for the PS5 by tools/libbuild/build_chromaprint.sh (NDEBUG: its debug.h
#    would otherwise pull iostreams/locales that the PS5 libc lacks; kissfft, internal
#    avresample, no exceptions; 21 objects incl. utils/base64) -> third_party/prebuilt/.
#  - src/psplay/song_id.hpp: FFmpeg decodes 25 s from the current position to 11025 Hz mono s16,
#    Chromaprint fingerprints it, api.acoustid.org answers title / artist / album / score.
#  - Music page: R3 (right stick press) = "What's this song?" for the song or radio playing. The answer
#    shows as a note (and on the phone page). Runs in a worker thread.
#  - Settings > Network > AcoustID key (setting 78): the free client key from acoustid.org/new-application,
#    typed once with the keyboard (/data/ps_play/config/acoustid.key).
#  - Also: Italian leftover in the Music hints ("In ordine", "Casuale", "Ripeti").
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
os.makedirs(os.path.join(ROOT, 'third_party/prebuilt'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'files', 'libchromaprint.a'), os.path.join(ROOT, 'third_party/prebuilt/libchromaprint.a'))
shutil.copyfile(os.path.join(HERE, 'files', 'chromaprint.h'), os.path.join(ROOT, 'src/psplay/chromaprint.h'))
shutil.copyfile(os.path.join(HERE, 'files', 'song_id.hpp'), os.path.join(ROOT, 'src/psplay/song_id.hpp'))
m = load('Makefile')
m = rep(m, '''$(PACBREW_SYSROOT)/lib/libssh2.a $(PACBREW_SYSROOT)/lib/liblua.a \\''',
        '''$(PACBREW_SYSROOT)/lib/libssh2.a $(PACBREW_SYSROOT)/lib/liblua.a \\
\tthird_party/prebuilt/libchromaprint.a \\''')
save('Makefile', m)
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/lua_plugins.hpp"   // v8.54: Lua catalog plugins', '#include "psplay/lua_plugins.hpp"   // v8.54: Lua catalog plugins\n#include "psplay/song_id.hpp"       // v8.55: song recognition')
# setting 78 (Network)
s = rep(s, '''            {T("Plugins", "Plugin"), &tool_row_, 0, 0, kJbNames},                                     // v8.54''',
        '''            {T("Plugins", "Plugin"), &tool_row_, 0, 0, kJbNames},                                     // v8.54
            {T("AcoustID key", "Chiave AcoustID"), &tool_row_, 0, 0, kJbNames},                       // v8.55''')
s = rep(s, '''            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, -1},   // v8.47 NETWORK: phone, FTP, debrid, hours, speed, rest, net test, scene news, WebUI, DLNA''',
        '''            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, 78, -1},   // v8.47 NETWORK (v8.55: + AcoustID key)''')
s = rep(s, '''        Row rows[78]; // v8.10..v8.40 + v8.54: plugins''', '''        Row rows[79]; // v8.10..v8.54 + v8.55: AcoustID key''')
s = rep(s, '''        rows[77] = {T("Plugins", "Plugin"), ""}; // v8.54''', '''        rows[78] = {T("AcoustID key", "Chiave AcoustID"), ""}; // v8.55
        std::snprintf(rows[78].value, 32, "%s", acoustid_key().empty() ? T("Not set", "Non impostata") : T("Set", "Impostata"));
        rows[77] = {T("Plugins", "Plugin"), ""}; // v8.54''')
s = rep(s, '''            else if (settings_sel_ == 77) plugins_open(feedback);     // v8.54: Lua plugins''', '''            else if (settings_sel_ == 77) plugins_open(feedback);     // v8.54: Lua plugins
            else if (settings_sel_ == 78) kbd_open(69, feedback, acoustid_key()); // v8.55: AcoustID key''')
s = rep(s, '''        if (kbd_target_ >= 64 && kbd_target_ <= 68) // v8.51: a field of the network-folder form''', '''        if (kbd_target_ == 69) // v8.55: AcoustID key
        {
            std::string k = q;
            while (!k.empty() && (k.back() == ' ' || k.back() == '\\n')) k.pop_back();
            while (!k.empty() && k.front() == ' ') k.erase(0, 1);
            ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/acoustid.key"), "wb")) { std::fprintf(f, "%s\\n", k.c_str()); std::fclose(f); }
            store_note_ = k.empty() ? T("AcoustID key removed", "Chiave AcoustID rimossa") : T("AcoustID key saved", "Chiave AcoustID salvata");
            return;
        }
        if (kbd_target_ >= 64 && kbd_target_ <= 68) // v8.51: a field of the network-folder form''')
impl = r'''    // ================= v8.55: song recognition =================
    std::atomic<bool> songid_busy_{false};
    std::mutex songid_mx_;
    std::string songid_result_;
    std::string acoustid_key() const
    {
        std::string k;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/acoustid.key"), "rb"))
        {
            char b[128] = {0};
            if (std::fgets(b, sizeof(b), f)) { b[std::strcspn(b, "\r\n ")] = 0; k = b; }
            std::fclose(f);
        }
        return k;
    }
    void songid_start(app::Feedback &feedback)
    {
        const std::string key = acoustid_key();
        if (key.empty())
        {
            store_note_ = T("Set the AcoustID key first: Settings > Network > AcoustID key",
                            "Imposta prima la chiave AcoustID: Impostazioni > Network > Chiave AcoustID");
            feedback.play(audio::Cue::error, 0.8f);
            return;
        }
        std::string src;
        double pos = 0;
        if (bgm_on_ && !bgm_path_.empty()) { src = bgm_path_; pos = video_.position(); }
        else if (!user_music_.current().empty()) src = user_music_.current();
        if (src.empty())
        {
            store_note_ = T("Play a song or a radio first", "Prima fai partire un brano o una radio");
            return;
        }
        if (songid_busy_.exchange(true)) return;
        store_note_ = T("Listening... (about 25 seconds of audio)", "Ascolto... (circa 25 secondi di audio)");
        feedback.play(audio::Cue::open, 0.8f);
        std::thread([this, src, pos, key] {
            psplay::log::thread_enter("song_id");
            std::string res, err;
            std::vector<int16_t> pcm;
            std::string fp;
            int dur = 0;
            psplay::SongMatch m;
            if (!psplay::song_decode(src, std::max(0.0, pos - 2.0), 25.0, pcm, err) || !psplay::song_fingerprint(pcm, fp, dur, err))
                res = std::string(T("Could not listen: ", "Impossibile ascoltare: ")) + err;
            else
            {
                std::string body;
                const std::string url = "https://api.acoustid.org/v2/lookup?client=" + key +
                                        "&meta=recordings+releasegroups&duration=" + std::to_string(dur) + "&fingerprint=" + fp;
                const int st = psplay::http_get(url, body, 1 << 20);
                if (st < 0) res = T("AcoustID not reachable", "AcoustID non raggiungibile");
                else if (!psplay::song_parse_acoustid(body, m, err)) res = std::string(T("Not recognised: ", "Non riconosciuto: ")) + err;
                else
                {
                    res = "\xE2\x99\xAA " + m.title + (m.artist.empty() ? "" : " \xE2\x80\x94 " + m.artist) +
                          (m.album.empty() ? "" : "  (" + m.album + ")") + "  " + std::to_string(m.score) + "%";
                    pp_webui_push_event(res.c_str());
                }
            }
            PPL_I("songid", "%s", res.c_str());
            std::lock_guard<std::mutex> lk(songid_mx_);
            songid_result_ = res;
            songid_busy_.store(false);
        }).detach();
    }
    void songid_tick()
    {
        std::lock_guard<std::mutex> lk(songid_mx_);
        if (songid_result_.empty()) return;
        store_note_ = songid_result_;
        mu_note_ = songid_result_;
        songid_result_.clear();
    }
'''
s = rep(s, '    // ================= v8.54: Lua catalog plugins =================', impl + '    // ================= v8.54: Lua catalog plugins =================')
s = rep(s, '''            if (input.is_pressed(Action::menu)) { radio_open(feedback); break; } // v8.20: radio''',
        '''            if (input.is_pressed(Action::menu)) { radio_open(feedback); break; } // v8.20: radio
            if (input.is_pressed(Action::r3)) { songid_start(feedback); break; } // v8.55: what's this song?''')
s = rep(s, '''        comic_tick();        // v8.24: open a comic once its pages are ready''', '''        comic_tick();        // v8.24: open a comic once its pages are ready
        songid_tick();       // v8.55: song recognition result''')
s = rep(s, '''        static const char *kModes[] = {"In ordine", "Casuale", "Ripeti"};''', '''        static const char *kModes[] = {"In order", "Shuffle", "Repeat"};
        static const char *kModesIt[] = {"In ordine", "Casuale", "Ripeti"};
        h.push_back({B::right_stick, T("What's this song?", "Che brano e'?"), B::none}); // v8.55''')
s = rep(s, '''        h.push_back({B::square, kModes[mu_mode_], B::none});''', '''        h.push_back({B::square, T(kModes[mu_mode_], kModesIt[mu_mode_]), B::none});''')
save('src/concepts/psplay.cpp', s)
print('patch_v855_a_song_id: ok')
