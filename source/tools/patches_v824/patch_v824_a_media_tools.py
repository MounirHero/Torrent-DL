# v8.24 (a): clips, live TV recording, comics, phone <-> console
#  - Remuxer (src/psplay/remux.hpp): copies part of a video or stream into an .mkv without
#    re-encoding (fast, same quality).
#  - Player Options: "Save clip (last 30 s)" -> /data/ps_play/clips; for IPTV, "Record" starts and
#    stops a recording of the channel -> /data/ps_play/recordings ("REC" shown while recording).
#    A recording opens a second connection to the channel: providers that allow one connection
#    per account will refuse it.
#  - Comics: .cbz/.cbr open in the file manager as a comic - pages extracted in the background,
#    shown in the photo viewer, Left/Right turn the page.
#  - Phone -> console at the same second: "Play on PS Play" on the phone page sends a link with a
#    start time (#t=seconds); the console opens it there.
#  - Console -> phone clipboard: the link of the video playing or of the Shop game you opened is
#    shown on the phone page with a Copy button (GET /api/clip).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copyfile(os.path.join(HERE, 'files', 'remux.hpp'), os.path.join(ROOT, 'src/psplay/remux.hpp'))

# ---------- WebUI: clipboard + play-at-time on the phone page ----------
w = load('src/ppcore/pp_webui.c')
w = rep(w, '''void pp_webui_push_event(const char *text)
{''', '''static char g_clip[1200]; /* v8.24: console -> phone clipboard */
void pp_webui_set_clip(const char *text)
{
    pthread_mutex_lock(&g_phone_mx);
    snprintf(g_clip, sizeof(g_clip), "%s", text ? text : "");
    pthread_mutex_unlock(&g_phone_mx);
}
void pp_webui_push_event(const char *text)
{''')
w = rep(w, '''    if (strcmp(path, "/api/now") == 0) {''', '''    if (strcmp(path, "/api/clip") == 0) { /* v8.24 */
        char js[2600], e[2500];
        pthread_mutex_lock(&g_phone_mx);
        json_esc(g_clip, e, sizeof(e));
        pthread_mutex_unlock(&g_phone_mx);
        snprintf(js, sizeof(js), "{\\"text\\":\\"%s\\"}", e);
        reply(fd, "200 OK", "application/json", js);
        goto cleanup;
    }
    if (strcmp(path, "/api/now") == 0) {''')
w = rep(w, '''"<button class='big' id='cont' onclick='cont()' style='display:none'>Continue on this phone</button></section>"''',
        '''"<button class='big' id='cont' onclick='cont()' style='display:none'>Continue on this phone</button>"
            "<h3 style='margin-top:30px'>From PS Play</h3><textarea id='clip' readonly style='height:70px'></textarea>"
            "<button class='big' onclick='cpy()'>Copy</button>"
            "<h3 style='margin-top:30px'>Play on PS Play</h3><input id='hu' placeholder='https://... video link' "
            "style='width:100%;padding:12px;font-size:16px;border-radius:12px;border:1px solid #2a3040;background:#141926;color:#e8eaf0'>"
            "<input id='ht' placeholder='start at mm:ss (optional)' style='width:100%;margin-top:8px;padding:12px;font-size:16px;"
            "border-radius:12px;border:1px solid #2a3040;background:#141926;color:#e8eaf0'>"
            "<button class='big' onclick='hand()'>Play on PS Play</button></section>"''')
w = rep(w, '''            "function upPhotos(){''', '''            "function cpy(){var t=$('#clip');t.select();try{document.execCommand('copy');toast('Copied')}catch(e){}}"
            "function clip(){fetch('/api/clip').then(function(r){return r.json()}).then(function(j){if($('#clip').value!=j.text)$('#clip').value=j.text}).catch(function(){})}"
            "function hand(){var u=$('#hu').value.trim();if(!u)return;var t=$('#ht').value.trim(),s=0;"
            "if(t){var p=t.split(':');s=p.length>1?(+p[0])*60+(+p[1]):+p[0]}"
            "fetch('/play?u='+encodeURIComponent(u+(s>0?'#t='+(s|0):''))).then(function(){toast('Sent to PS Play')})}"
            "setInterval(clip,3000);clip();"
            "function upPhotos(){''')
save('src/ppcore/pp_webui.c', w)
h = load('src/ppcore/pp_webui.h')
h = rep(h, 'int pp_webui_take_text(char *out, int cap);', 'int pp_webui_take_text(char *out, int cap);\nvoid pp_webui_set_clip(const char *text); /* v8.24 */')
save('src/ppcore/pp_webui.h', h)

# ---------- app ----------
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/bt_remote.hpp"            // v8.07: torrent nel servizio in background',
        '#include "psplay/bt_remote.hpp"            // v8.07: torrent nel servizio in background\n#include "psplay/remux.hpp"                // v8.24: clips and recordings')
# play-at-time from the phone
s = rep(s, '''            case PP_WEBUI_CMD_PLAY:
                webui_cmd_file("play|" + arg + "|" + arg.substr(arg.rfind('/') + 1));
                break;''', '''            case PP_WEBUI_CMD_PLAY:
            {
                std::string u = arg; // v8.24: "#t=seconds" = start there (handoff from the phone)
                const std::size_t tp = u.rfind("#t=");
                if (tp != std::string::npos) { handoff_seek_ = std::atof(u.c_str() + tp + 3); u.erase(tp); }
                webui_cmd_file("play|" + u + "|" + u.substr(u.rfind('/') + 1));
                break;
            }''')
s = rep(s, '''            resume_checked_ = true;
            sub_delay_ = 0.0; // v8.19: a new video starts in sync''', '''            resume_checked_ = true;
            sub_delay_ = 0.0; // v8.19: a new video starts in sync
            pp_webui_set_clip(media_path_.c_str()); // v8.24: the phone can copy this link
            if (handoff_seek_ > 1.0) // v8.24: started from the phone at a given second
            {
                video_.seek_rel(handoff_seek_);
                handoff_seek_ = 0;
                resume_checked_ = true;
            }''')
# Options menu: clip + record
s = rep(s, '''    static constexpr int kVoptN = 21, kVoptVis = 12; // v8.19: + subtitle delay, headphone mode
    static constexpr int kVoptOrder[kVoptN] = {0, 13, 1, 12, 14, 7, 8, 9, 10, 2, 15, 20, 3, 16, 19, 5, 6, 4, 17, 18, 11};''',
        '''    static constexpr int kVoptN = 23, kVoptVis = 12; // v8.19; v8.24: + clip, record
    static constexpr int kVoptOrder[kVoptN] = {0, 13, 1, 12, 14, 7, 8, 9, 10, 2, 15, 20, 3, 16, 19, 5, 6, 4, 17, 18, 21, 22, 11};''')
s = rep(s, '''                                  T("Subtitle delay", "Ritardo sottotitoli"),
                                  T("Headphone mode", "Modalità cuffie")};''', '''                                  T("Subtitle delay", "Ritardo sottotitoli"),
                                  T("Headphone mode", "Modalità cuffie"),
                                  T("Save clip (last 30 s)", "Salva clip (ultimi 30 s)"),
                                  T("Record (live TV)", "Registra (TV in diretta)")};''')
s = rep(s, '''            std::snprintf(val[20], 48, "%s", headphone_ ? "ON" : "OFF");''', '''            std::snprintf(val[20], 48, "%s", headphone_ ? "ON" : "OFF");
            std::snprintf(val[21], 48, "%s", clip_mux_.running() ? T("saving...", "salvataggio...") : "X");
            if (rec_mux_.running())
                std::snprintf(val[22], 48, "REC %d:%02d", static_cast<int>(rec_mux_.seconds()) / 60, static_cast<int>(rec_mux_.seconds()) % 60);
            else
                std::snprintf(val[22], 48, "%s", from_iptv_ ? "OFF" : "-");''')
s = rep(s, '''                    case 19: // v8.19: subtitle delay''', '''                    case 21: // v8.24: save the last 30 seconds as a clip
                        clip_save();
                        break;
                    case 22: // v8.24: record the live channel
                        rec_toggle();
                        break;
                    case 19: // v8.19: subtitle delay''')
impl = r'''    // ================= v8.24: clips, recordings, comics, handoff =================
    double handoff_seek_ = 0;
    psplay::Remuxer clip_mux_, rec_mux_;
    static std::string safe_name(std::string n)
    {
        for (char &c : n) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '.') c = '_';
        if (n.size() > 60) n.resize(60);
        return n;
    }
    static std::string stamp()
    {
        char b[32];
        const std::time_t now = std::time(nullptr);
        std::tm lt{};
        localtime_r(&now, &lt);
        std::strftime(b, sizeof(b), "%Y%m%d-%H%M%S", &lt);
        return b;
    }
    void clip_save()
    {
        if (clip_mux_.running() || media_path_.empty()) return;
        if (from_iptv_) { store_note_ = T("Live TV: use Record instead", "TV in diretta: usa Registra"); return; }
        ::mkdir(psplay::dp("/data/ps_play/clips"), 0777);
        const std::string out = std::string(psplay::dp("/data/ps_play/clips")) + "/" + safe_name(media_name_) + "_" + stamp() + ".mkv";
        const double from = std::max(0.0, video_.position() - 30.0);
        clip_mux_.start(media_path_, out, from, video_.position() - from);
        store_note_ = std::string(T("Saving clip: ", "Salvo la clip: ")) + out.substr(out.rfind('/') + 1);
    }
    void rec_toggle()
    {
        if (rec_mux_.running())
        {
            rec_mux_.stop();
            store_note_ = std::string(T("Recording saved: ", "Registrazione salvata: ")) + rec_mux_.out();
            return;
        }
        if (!from_iptv_ || media_path_.empty()) { store_note_ = T("Recording is for live TV channels", "La registrazione e' per i canali TV"); return; }
        ::mkdir(psplay::dp("/data/ps_play/recordings"), 0777);
        const std::string out = std::string(psplay::dp("/data/ps_play/recordings")) + "/" + safe_name(media_name_) + "_" + stamp() + ".mkv";
        rec_mux_.start(media_path_, out, 0, -1);
        store_note_ = T("Recording... (Options > Record again to stop)", "Registrazione... (Options > Registra di nuovo per fermare)");
    }
    void draw_rec_badge(gfx::DrawList &list) const
    {
        if (!rec_mux_.running()) return;
        const float a = 0.6f + 0.4f * std::sin(static_cast<float>(clock_) * 4.0f);
        list.rounded_rect({1700, 40, 180, 54}, 27, Color::rgb(0x000000, 0.6f));
        list.circle(1730, 67, 10, Color::rgb(0xff3b30, a));
        char t[32];
        std::snprintf(t, sizeof(t), "REC %d:%02d", static_cast<int>(rec_mux_.seconds()) / 60, static_cast<int>(rec_mux_.seconds()) % 60);
        ui::text(list, context_.fonts.semibold, t, 1752, 76, 24, kWhite);
    }
    // comics: pages of a .cbz/.cbr, shown by the photo viewer
    std::vector<std::string> comic_pages_;
    std::atomic<int> comic_state_{0}; // 1 extracting, 2 ready, 3 failed
    std::string comic_dir_;
    static bool nat_less(const std::string &a, const std::string &b)
    {
        std::size_t i = 0, j = 0;
        while (i < a.size() && j < b.size())
        {
            if (std::isdigit(static_cast<unsigned char>(a[i])) && std::isdigit(static_cast<unsigned char>(b[j])))
            {
                long x = 0, y = 0;
                while (i < a.size() && std::isdigit(static_cast<unsigned char>(a[i]))) x = x * 10 + (a[i++] - '0');
                while (j < b.size() && std::isdigit(static_cast<unsigned char>(b[j]))) y = y * 10 + (b[j++] - '0');
                if (x != y) return x < y;
            }
            else
            {
                const char ca = static_cast<char>(std::tolower(static_cast<unsigned char>(a[i]))),
                           cb = static_cast<char>(std::tolower(static_cast<unsigned char>(b[j])));
                if (ca != cb) return ca < cb;
                ++i; ++j;
            }
        }
        return a.size() < b.size();
    }
    void comic_open(const std::string &path, app::Feedback &feedback)
    {
        if (comic_state_.load() == 1) return;
        std::uint32_t h = 2166136261u;
        for (char c : path) { h ^= static_cast<unsigned char>(c); h *= 16777619u; }
        char d[64];
        std::snprintf(d, sizeof(d), "/comic_%08x", h);
        ::mkdir(psplay::dp("/data/ps_play/cache"), 0777);
        comic_dir_ = std::string(psplay::dp("/data/ps_play/cache")) + d;
        comic_state_.store(1);
        store_note_ = T("Opening the comic...", "Apro il fumetto...");
        feedback.play(audio::Cue::open, 0.85f);
        const std::string dir = comic_dir_;
        std::thread([this, path, dir] {
            ::mkdir(dir.c_str(), 0777);
            struct stat st {};
            bool have = false;
            if (DIR *dd = ::opendir(dir.c_str())) { while (dirent *e = ::readdir(dd)) if (e->d_name[0] != '.') have = true; ::closedir(dd); }
            if (!have) pp_arch_extract_here(path.c_str(), dir.c_str());
            std::vector<std::pair<std::string, std::string>> found;
            scan_media_into(dir.c_str(), {"jpg", "jpeg", "png", "webp", "gif", "bmp"}, found, 3);
            std::vector<std::string> pages;
            for (const auto &f : found) if (::stat(f.second.c_str(), &st) == 0) pages.push_back(f.second);
            std::sort(pages.begin(), pages.end(), nat_less);
            comic_pages_.swap(pages);
            comic_state_.store(comic_pages_.empty() ? 3 : 2);
        }).detach();
    }
    void comic_tick()
    {
        if (comic_state_.load() == 3) { comic_state_.store(0); store_note_ = T("No pages found in this comic", "Nessuna pagina in questo fumetto"); }
        if (comic_state_.load() != 2) return;
        comic_state_.store(0);
        media_path_ = comic_pages_.front();
        media_name_ = media_path_.substr(media_path_.rfind('/') + 1);
        photo_rot_ = 0;
        photo_from_gallery_ = false;
        comic_mode_ = true;
        page_ = Page::player;
        apply_palette(false);
    }
    bool comic_mode_ = false;
'''
s = rep(s, '    // ================= v8.23: family =================', impl + '    // ================= v8.23: family =================')
s = rep(s, '''        day_limit_tick(dt);  // v8.23: daily video limit''', '''        day_limit_tick(dt);  // v8.23: daily video limit
        comic_tick();        // v8.24: open a comic once its pages are ready
        if (comic_mode_ && page_ != Page::player) comic_mode_ = false;''')
s = rep(s, '''        draw_saver(frame.overlay); // v8.21: photo screensaver (above everything)''',
        '''        draw_rec_badge(frame.overlay); // v8.24
        draw_saver(frame.overlay); // v8.21: photo screensaver (above everything)''')
# photo_step: comic pages first
s = rep(s, '''        std::vector<std::string> list;
        if (photo_from_gallery_ && !albums_.empty() &&''', '''        std::vector<std::string> list;
        if (comic_mode_ && !comic_pages_.empty()) // v8.24: comic pages
            list = comic_pages_;
        else if (photo_from_gallery_ && !albums_.empty() &&''')
# file manager: .cbz/.cbr open as comics
s = rep(s, '''    void fm_open(app::Feedback &feedback)
    {
        if (entries_.empty() || files_sel_ >= static_cast<int>(entries_.size()))
            return;''', '''    void fm_open(app::Feedback &feedback)
    {
        if (entries_.empty() || files_sel_ >= static_cast<int>(entries_.size()))
            return;
        if (!entries_[static_cast<std::size_t>(files_sel_)].is_dir &&
            has_ext(entries_[static_cast<std::size_t>(files_sel_)].name.c_str(), {"cbz", "cbr"})) // v8.24: comics
        {
            comic_open(fm_full(entries_[static_cast<std::size_t>(files_sel_)]), feedback);
            return;
        }''')
# clipboard: the Shop game opened
s = rep(s, '''            const int sr = start_download(item.name, url, psplay::Downloader::kDir()); // v7.80''',
        '''            pp_webui_set_clip(url.c_str()); // v8.24: the phone can copy the link
                    const int sr = start_download(item.name, url, psplay::Downloader::kDir()); // v7.80''')
save('src/concepts/psplay.cpp', s)
print('patch_v824_a_media_tools: ok')
