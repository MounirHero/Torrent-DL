# v8.58 (a): screen reader (idea 89) - espeak-ng, Italian and English
#  - third_party/prebuilt/libespeak-ng.a (tools/libbuild/build_espeak.sh, 37 objects) + headers in
#    src/espeak-ng/. Voice data (tools/libbuild/build_espeak_data.sh: phonemes, intonation, it/en
#    dictionaries, 2 language files - 8 files, ~1 MB) in assets/espeak-ng-data, also embedded in the
#    executable (the console may not find the install folder; then only embedded assets exist).
#  - src/psplay/speech.hpp: one worker owns espeak-ng; a new sentence stops the current one.
#  - Mixer: a third stream slot (2) for the voice; its gain is 0 between sentences (no underrun noise).
#    StreamRing gains request_flush() (producer side; the audio thread drops the buffer on its next read).
#  - Settings > General > Screen reader (setting 81, on/off). It reads the selected home tile, settings
#    row (with its value, ON/OFF for switches), list-panel item, file manager entry, tile-menu item, and
#    the app's notes. Each place remembers its own last text (no ping-pong between places); changing
#    page resets them, so you hear where you are.
import io, os, shutil, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
F = os.path.join(HERE, 'files')
os.makedirs(os.path.join(ROOT, 'third_party/prebuilt'), exist_ok=True)
shutil.copyfile(os.path.join(F, 'libespeak-ng.a'), os.path.join(ROOT, 'third_party/prebuilt/libespeak-ng.a'))
for d, dst in (('espeak-ng', 'src/espeak-ng'), ('espeak-ng-data', 'assets/espeak-ng-data')):
    t = os.path.join(ROOT, dst)
    if os.path.exists(t): shutil.rmtree(t)
    shutil.copytree(os.path.join(F, d), t)
shutil.copyfile(os.path.join(F, 'speech.hpp'), os.path.join(ROOT, 'src/psplay/speech.hpp'))
m = load('Makefile')
m = rep(m, '''third_party/prebuilt/libvncclient.a \\''', '''third_party/prebuilt/libvncclient.a third_party/prebuilt/libespeak-ng.a \\''')
save('Makefile', m)
# mixer: third stream slot
mx = load('src/audio/mixer.hpp')
mx = rep(mx, '''    static constexpr std::size_t kStreams = 2;     // music decks, for crossfades''',
         '''    static constexpr std::size_t kStreams = 3;     // music decks (0, 1) + v8.58: screen reader voice (2)''')
save('src/audio/mixer.hpp', mx)
r = load('src/audio/stream_ring.hpp')
r = rep(r, '''    // Consumer: copies up to frames stereo frames; returns how many were there.
    std::size_t read(float *stereo, std::size_t frames)
    {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);''', '''    // v8.58: producer side - ask the consumer to drop everything buffered (done on its next read)
    void request_flush() { flush_req_.store(true, std::memory_order_release); }

    // Consumer: copies up to frames stereo frames; returns how many were there.
    std::size_t read(float *stereo, std::size_t frames)
    {
        if (flush_req_.exchange(false, std::memory_order_acq_rel)) // v8.58
            tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release);
        const std::size_t tail = tail_.load(std::memory_order_relaxed);''')
r = rep(r, '''    std::atomic<std::size_t> tail_{0}; // frames read, ever''', '''    std::atomic<std::size_t> tail_{0}; // frames read, ever
    std::atomic<bool> flush_req_{false}; // v8.58''')
save('src/audio/stream_ring.hpp', r)
# embedded assets: + the voice data
g = load('tools/gen_embedded_assets.py')
g = rep(g, '''        [os.path.join(root, 'assets/psplay-logo.jpg'), os.path.join(root, 'assets/payload_store.txt')]''',
        '''        [os.path.join(root, 'assets/psplay-logo.jpg'), os.path.join(root, 'assets/payload_store.txt')] + \\
        sorted(f for f in glob.glob(os.path.join(root, 'assets/espeak-ng-data/**/*'), recursive=True) if os.path.isfile(f))  # v8.58''')
save('tools/gen_embedded_assets.py', g)
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_embedded_assets.py'), ROOT], check=True, stdout=subprocess.DEVNULL)

s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/vnc_client.hpp"    // v8.57: remote desktop', '#include "psplay/vnc_client.hpp"    // v8.57: remote desktop\n#include "psplay/speech.hpp"        // v8.58: screen reader')
# setting 81 (General)
s = rep(s, '''            {T("Remote desktop (VNC)", "Desktop remoto (VNC)"), &tool_row_, 0, 0, kJbNames},           // v8.57''',
        '''            {T("Remote desktop (VNC)", "Desktop remoto (VNC)"), &tool_row_, 0, 0, kJbNames},           // v8.57
            {T("Screen reader", "Lettore dello schermo"), &tool_row_, 0, 0, kJbNames},                 // v8.58''')
s = rep(s, '''            {2, 0, 1, 17, 18, 19, 8, 45, 50, 26, -1},       // general''', '''            {2, 81, 0, 1, 17, 18, 19, 8, 45, 50, 26, -1},   // general (v8.58: + screen reader)''')
s = rep(s, '''        Row rows[81]; // v8.10..v8.56 + v8.57: remote desktop''', '''        Row rows[82]; // v8.10..v8.57 + v8.58: screen reader''')
s = rep(s, '''        rows[80] = {T("Remote desktop (VNC)", "Desktop remoto (VNC)"), ""}; // v8.57''', '''        rows[81] = {T("Screen reader", "Lettore dello schermo"), ""}; // v8.58 (Yes/No -> ON/OFF pill)
        std::snprintf(rows[81].value, 32, "%s", kOnOff[sr_on_ ? 1 : 0]);
        rows[80] = {T("Remote desktop (VNC)", "Desktop remoto (VNC)"), ""}; // v8.57''')
s = rep(s, '''            else if (settings_sel_ == 80) vncform_open(feedback);    // v8.57: remote desktop''', '''            else if (settings_sel_ == 81) sr_toggle(feedback);         // v8.58: screen reader
            else if (settings_sel_ == 80) vncform_open(feedback);    // v8.57: remote desktop''')
s = rep(s, '''            if (FILE *zf = std::fopen(psplay::dp("/data/ps_play/config/text_size.txt"), "rb")) // v8.40''', '''            if (FILE *rf = std::fopen(psplay::dp("/data/ps_play/config/screenreader.txt"), "rb")) // v8.58
            { int v = 0; if (std::fscanf(rf, "%d", &v) == 1) sr_on_ = v != 0; std::fclose(rf); }
            if (FILE *zf = std::fopen(psplay::dp("/data/ps_play/config/text_size.txt"), "rb")) // v8.40''')
s = rep(s, '''        comic_tick();        // v8.24: open a comic once its pages are ready''', '''        comic_tick();        // v8.24: open a comic once its pages are ready
        sr_tick();           // v8.58: screen reader''')
impl = r'''    // ================= v8.58: screen reader =================
    mutable psplay::Speech speech_{"/app0/assets"}; // data: /app0/assets/espeak-ng-data (redirected copy)
    bool sr_on_ = false, sr_attached_ = false, sr_gain_up_ = false, sr_fail_noted_ = false;
    Page sr_page_ = Page::home;
    std::string sr_note_last_;
    mutable std::string sr_last_[8]; // per place: 0 home, 1 settings, 2 list panel, 3 files, 4 tile menu, 5 notes
    void sr_say(int place, const std::string &text) const
    {
        if (!sr_on_ || text.empty() || place < 0 || place >= 8 || sr_last_[place] == text) return;
        sr_last_[place] = text;
        speech_.say(text, lang_ == 1 ? "it" : "en");
    }
    void sr_toggle(app::Feedback &feedback)
    {
        sr_on_ = !sr_on_;
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/screenreader.txt"), "wb")) { std::fprintf(f, "%d\n", sr_on_ ? 1 : 0); std::fclose(f); }
        for (auto &l : sr_last_) l.clear();
        if (sr_on_) { sr_tick(); speech_.say(T("Screen reader on", "Lettore dello schermo attivo"), lang_ == 1 ? "it" : "en"); }
        else speech_.say("", "en"); // stops and flushes
        feedback.play(audio::Cue::toggle, 0.85f);
    }
    void sr_tick()
    {
        if (!context_.mixer) return;
        if (sr_on_ && !sr_attached_)
        {
            context_.mixer->swap_stream(2, &speech_.ring());
            context_.mixer->set_stream_gain(2, 0.0f, 0.0f);
            sr_attached_ = true;
        }
        if (!sr_attached_) return;
        const bool want = sr_on_ && speech_.busy();
        if (want != sr_gain_up_) { context_.mixer->set_stream_gain(2, want ? 1.0f : 0.0f, want ? 0.0f : 0.15f); sr_gain_up_ = want; }
        if (!sr_on_) return;
        if (speech_.failed() && !sr_fail_noted_) { sr_fail_noted_ = true; store_note_ = T("Screen reader: voice data not found", "Lettore dello schermo: dati della voce non trovati"); }
        if (page_ != sr_page_) { sr_page_ = page_; for (auto &l : sr_last_) l.clear(); } // new page: say where you are
        if (store_note_ != sr_note_last_) { sr_note_last_ = store_note_; if (!store_note_.empty()) { sr_last_[5].clear(); sr_say(5, store_note_); } }
    }
'''
s = rep(s, '    // ================= v8.57: remote desktop (VNC) =================', impl + '    // ================= v8.57: remote desktop (VNC) =================')
# hooks
s = rep(s, '''            const bool focused = c == tab.column;
            Rect r = tile_rect(c, focused);''', '''            const bool focused = c == tab.column;
            if (focused && page_ == Page::home && !zone_tabs_) sr_say(0, tile_label(tile)); // v8.58
            Rect r = tile_rect(c, focused);''')
s = rep(s, '''            const int i = grp[gi];
            const bool sel = i == settings_sel_;
            if (sel)
            {''', '''            const int i = grp[gi];
            const bool sel = i == settings_sel_;
            if (sel) // v8.58: label and value (ON / OFF for switches)
                sr_say(1, std::string(rows[i].label) + ", " +
                              (rows[i].toggle >= 0 ? std::string(rows[i].toggle ? "ON" : "OFF") : std::string(rows[i].value)));
            if (sel)
            {''')
s = rep(s, '''            if (sel) list.rounded_rect({card.x + 40, y - 6, card.w - 80, 46}, 12, page_accent_.with_alpha(0.25f));''',
        '''            if (sel) list.rounded_rect({card.x + 40, y - 6, card.w - 80, 46}, 12, page_accent_.with_alpha(0.25f));
            if (sel) sr_say(2, items[static_cast<std::size_t>(i)].text); // v8.58''')
s = rep(s, '''            if (sel) list.rounded_rect({c.x + 14, y, c.w - 28, rh - 10}, 14, page_accent_.with_alpha(0.3f));''',
        '''            if (sel) list.rounded_rect({c.x + 14, y, c.w - 28, rh - 10}, 14, page_accent_.with_alpha(0.3f));
            if (sel) sr_say(4, items[static_cast<std::size_t>(i)].second); // v8.58''')
s = rep(s, '''            draw_fm_dual(list); // v8.41: two panes
            return;
        }''', '''            draw_fm_dual(list); // v8.41: two panes
            return;
        }
        if (files_sel_ >= 0 && files_sel_ < static_cast<int>(entries_.size())) // v8.58
            sr_say(3, entries_[static_cast<std::size_t>(files_sel_)].name +
                          (entries_[static_cast<std::size_t>(files_sel_)].is_dir ? T(", folder", ", cartella") : ""));''')
save('src/concepts/psplay.cpp', s)
print('patch_v858_a_screen_reader: ok')
