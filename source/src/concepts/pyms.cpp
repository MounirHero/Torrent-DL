// PYMS (PYMS00000) - Prospero PS Play YouTube Music: music and videos in one app, with one player.
// The same eboot as PS Play (concept_registry() picks this concept when /app0/sce_sys/param.json says PYMS00000), but
// independent at run time: the data root is /data/pyms from the first moment, so everything the PS Play modules keep
// through dp() (the player's settings, the cover cache, the YouTube preferences) lives there, and so do the two Google
// accounts (ytm_auth.json for YouTube Music, yt_auth.json for YouTube). Nothing of /data/ps_play is read or written.
// Reused from PS Play: ytm_list / yt_list / yt_player / ms_any_resolve (media_servers.hpp, more_media.hpp), the FFmpeg
// VideoPlayer (video_engine_ps5.hpp: audio into the mixer's slot 1, RGBA frames for a texture), CoverCache, the
// device-code sign-in (yt_device_login).
#include "app/concept.hpp"
#include "audio/mixer.hpp"
#include "concepts/concepts.hpp"
#include "gfx/gl_batch.hpp"
#include "ppcore/cJSON.h"
#include "psplay/bp_util.hpp"
#include "psplay/cover_cache.hpp"
#include "psplay/net.hpp"
#include "psplay/media_servers.hpp"
#include "psplay/more_media.hpp"
#include "psplay/paths.hpp"
#include "psplay/qr.hpp"
#include "psplay/video_engine.hpp"
#include "ui/components/keyboard.hpp"
#include "ui/fonts.hpp"
#include "ui/glyphs.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}
extern "C" void ppapp_set_base(const char *data_root);
extern "C" int pp_ime_open(const char *title, const char *initial, int max_len, int type); // the PS5 system keyboard (ppcore/pp_ime.c)
extern "C" int pp_ime_poll(char *out, std::size_t cap);                                // 0 open, 1 confirmed, else closed
extern "C" void pp_ime_abort(void);

namespace hui::concepts
{
namespace
{
using gfx::Color;
using gfx::Rect;
using psplay::ms::Item;

const Color kBg0 = Color::rgb(0x0a0710), kBg1 = Color::rgb(0x1c0b1a), kAcc = Color::rgb(0xff3b5c), kAcc2 = Color::rgb(0xff4fb0),
            kAccL = Color::rgb(0xffc4d3), kAccDk = Color::rgb(0x2a0612), kWhite = Color::rgb(0xffffff), kSub = Color::rgb(0xcdbecd),
            kDim = Color::rgb(0x968496), kPanel = Color::rgb(0x1e0e1e);

enum Sec { kHome, kPlaying, kVideos, kLibrary, kSearch, kSettings, kSecCount };
const char *kSecName[kSecCount] = {"Home", "Playing", "Videos", "Library", "Search", "Settings"};

struct Page
{
    std::string node, title;
    std::vector<Item> items;
    int sel = 0;
    bool loading = false, loaded = false;
    std::string err;
};

std::string clock_text(double s)
{
    if (!(s > 0)) return "0:00";
    const int t = static_cast<int>(s), h = t / 3600, m = (t / 60) % 60, sec = t % 60;
    char b[24];
    if (h) std::snprintf(b, sizeof b, "%d:%02d:%02d", h, m, sec); else std::snprintf(b, sizeof b, "%d:%02d", m, sec);
    return b;
}
std::string cut(const std::string &s, std::size_t n) { return s.size() <= n ? s : s.substr(0, n - 3) + "..."; }
const char *kChips[] = {"Home", "Subscriptions", "Channels", "History", "Liked", "Watch later", "Your channel", "Upload"};
const char *kChipNode[] = {"", "yt:b:FEsubscriptions", "ytsubs:", "yt:b:FEhistory", "yt:b:VLLL", "yt:b:VLWL", "", ""};
enum { kChipChannel = 6, kChipUpload = 7, kChipCount = 8 };
struct Cat { const char *name; int id; };
const Cat kCats[] = {{"Gaming", 20}, {"Music", 10}, {"Entertainment", 24}, {"People & Blogs", 22}, {"Film & Animation", 1}, {"Education", 27},
                     {"Science & Technology", 28}, {"Howto & Style", 26}, {"Sports", 17}, {"Travel & Events", 19}, {"Comedy", 23},
                     {"Autos & Vehicles", 2}, {"News & Politics", 25}, {"Nonprofits & Activism", 29}};
const char *kThumb[] = {"YouTube chooses it", "From the video at 25%", "From the video at 50%", "From the video at 75%", "Your own image"};
// one frame of a local video, scaled to 1280x720 at most, as RGB (the upload's thumbnail): FFmpeg directly, so the player
// that plays the music is not touched
bool grab_frame_at(const std::string &path, double frac, std::vector<unsigned char> &rgb, int &w, int &h, double &dur, int &src_w, int &src_h)
{
    AVFormatContext *fc = nullptr;
    if (avformat_open_input(&fc, path.c_str(), nullptr, nullptr) < 0) return false;
    bool ok = false;
    if (avformat_find_stream_info(fc, nullptr) >= 0)
    {
        const int vs = av_find_best_stream(fc, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        dur = fc->duration > 0 ? static_cast<double>(fc->duration) / AV_TIME_BASE : 0.0;
        const AVCodec *dec = vs >= 0 ? avcodec_find_decoder(fc->streams[vs]->codecpar->codec_id) : nullptr;
        AVCodecContext *cc = dec ? avcodec_alloc_context3(dec) : nullptr;
        if (cc && avcodec_parameters_to_context(cc, fc->streams[vs]->codecpar) >= 0 && avcodec_open2(cc, dec, nullptr) >= 0)
        {
            if (dur > 0) av_seek_frame(fc, -1, static_cast<int64_t>(dur * frac * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
            AVPacket *pk = av_packet_alloc();
            AVFrame *fr = av_frame_alloc();
            for (int n = 0; n < 900 && !ok && av_read_frame(fc, pk) >= 0; ++n)
            {
                if (pk->stream_index == vs && avcodec_send_packet(cc, pk) >= 0 && avcodec_receive_frame(cc, fr) >= 0 && fr->width > 0)
                {
                    int ow = fr->width, oh = fr->height;
                    src_w = fr->width; src_h = fr->height;   // the video's own resolution (the frame is scaled down)
                    if (ow > 1280) { oh = oh * 1280 / ow; ow = 1280; }
                    if (oh > 720) { ow = ow * 720 / oh; oh = 720; }
                    SwsContext *sw = sws_getContext(fr->width, fr->height, static_cast<AVPixelFormat>(fr->format), ow, oh, AV_PIX_FMT_RGB24, SWS_BILINEAR, nullptr, nullptr, nullptr);
                    if (sw)
                    {
                        rgb.resize(static_cast<std::size_t>(ow) * oh * 3);
                        std::uint8_t *dst[4] = {rgb.data(), nullptr, nullptr, nullptr};
                        int ls[4] = {ow * 3, 0, 0, 0};
                        sws_scale(sw, fr->data, fr->linesize, 0, fr->height, dst, ls);
                        sws_freeContext(sw);
                        w = ow; h = oh; ok = true;
                    }
                }
                av_packet_unref(pk);
            }
            av_frame_free(&fr);
            av_packet_free(&pk);
        }
        if (cc) avcodec_free_context(&cc);
    }
    avformat_close_input(&fc);
    return ok;
}
const char *kPrivacy[] = {"private", "unlisted", "public"};
// a YouTube result keeps its grid fields in sub: channel \t duration \t views [\t upload date]
struct Meta { std::string channel, duration, views, when; };
Meta meta(const Item &it)
{
    Meta m; std::string f[4]; int k = 0;
    for (char c : it.sub) { if (c == '\t' && k < 3) ++k; else f[k] += c; }
    if (k == 0) { m.channel = it.sub; return m; }
    m.channel = f[0]; m.duration = f[1]; m.views = f[2]; m.when = f[3];
    return m;
}

const Color kClear = Color::rgb(0x000000, 0.0f);
// vector icons: the font atlases have no glyphs for these symbols (Inter has the arrows, the middle dot and the play mark)
void vicon(gfx::DrawList &l, int kind, float cx, float cy, float s, Color c)
{
    const float w = std::max(2.0f, s * 0.09f);
    switch (kind)
    {
    case 0: // home
        l.line(cx - s * .4f, cy - s * .02f, cx, cy - s * .4f, w, c); l.line(cx, cy - s * .4f, cx + s * .4f, cy - s * .02f, w, c);
        l.bordered_rect({cx - s * .27f, cy - s * .08f, s * .54f, s * .44f}, s * .05f, kClear, w, c); break;
    case 1: { const float xy[] = {cx - s * .28f, cy - s * .38f, cx + s * .38f, cy, cx - s * .28f, cy + s * .38f}; l.polygon(xy, 3, c); break; } // play
    case 2: { l.bordered_rect({cx - s * .42f, cy - s * .3f, s * .84f, s * .6f}, s * .1f, kClear, w, c);                                  // videos
              const float xy[] = {cx - s * .1f, cy - s * .14f, cx + s * .16f, cy, cx - s * .1f, cy + s * .14f}; l.polygon(xy, 3, c); break; }
    case 3: // library
        l.bordered_rect({cx - s * .38f, cy - s * .36f, s * .14f, s * .72f}, s * .03f, kClear, w, c);
        l.bordered_rect({cx - s * .16f, cy - s * .36f, s * .14f, s * .72f}, s * .03f, kClear, w, c);
        l.line(cx + s * .1f, cy - s * .3f, cx + s * .34f, cy + s * .34f, w, c); break;
    case 4: l.ring(cx - s * .08f, cy - s * .08f, s * .26f, w, c); l.line(cx + s * .12f, cy + s * .12f, cx + s * .38f, cy + s * .38f, w * 1.2f, c); break; // search
    case 5: // settings: three sliders
        for (int i = 0; i < 3; ++i) { const float y = cy - s * .28f + i * s * .28f; l.line(cx - s * .38f, y, cx + s * .38f, y, w, c); l.circle(cx + (i == 1 ? s * .15f : -s * .12f), y, s * .09f, c); }
        break;
    case 6: l.rounded_rect({cx - s * .3f, cy - s * .36f, s * .2f, s * .72f}, s * .05f, c); l.rounded_rect({cx + s * .1f, cy - s * .36f, s * .2f, s * .72f}, s * .05f, c); break; // pause
    case 7: case 8: { // previous, next
        const float k = kind == 8 ? 1.0f : -1.0f;
        const float xy[] = {cx - s * .3f * k, cy - s * .32f, cx + s * .16f * k, cy, cx - s * .3f * k, cy + s * .32f}; l.polygon(xy, 3, c);
        l.rounded_rect({cx + (k > 0 ? s * .2f : -s * .32f), cy - s * .32f, s * .12f, s * .64f}, s * .03f, c); break; }
    default: break;
    }
}

std::string human_size(long long b) { char t[32]; if (b >= 1073741824LL) std::snprintf(t, sizeof t, "%.1f GB", b / 1073741824.0); else std::snprintf(t, sizeof t, "%.0f MB", b / 1048576.0); return t; }
bool is_video_item(const Item &it) { return it.id.rfind("yt:v:", 0) == 0 || (!it.play.empty() && it.play.rfind("ytm:", 0) != 0); }

bool subs_list(std::vector<Item> &out, std::string &err); // your subscriptions (YouTube Data API)

class Pyms final : public app::Concept
{
  public:
    explicit Pyms(app::Context &context) : context_(context)
    {
        // independent from PS Play: every dp("/data/ps_play/...") now lands in /data/pyms
        ::mkdir("/data/pyms", 0777);
        ::mkdir("/data/pyms/config", 0777);
        psplay::data_root_store() = "/data/pyms";
        ppapp_set_base("/data/pyms");
        psplay::CoverCache::get().set_root(psplay::data_root());
        if (FILE *f = std::fopen("/data/pyms/config/pip_style.txt", "rb")) { if (std::fscanf(f, "%d", &pip_style_) != 1) pip_style_ = 0; std::fclose(f); }
        kbd_.on_text = [this](std::string_view t) { query_.append(t.data(), t.size()); };
        kbd_.on_backspace = [this] { if (!query_.empty()) { do query_.pop_back(); while (!query_.empty() && (static_cast<unsigned char>(query_.back()) & 0xC0) == 0x80); } };
        kbd_.on_done = [this] { kbd_open_ = false; run_search(); };
        kbd_.set_bounds({300, 300, 1320, 640});
        // the roots
        open_page(kHome, "", "Home");
        open_page(kVideos, "", "Videos");
        Page lib;
        lib.title = "Library";
        lib.loaded = true;
        for (const auto &a : {std::make_pair("ytm:b:FEmusic_liked_videos", "Songs you like"), std::make_pair("ytm:b:FEmusic_liked_albums", "Albums"),
                              std::make_pair("ytm:b:FEmusic_library_corpus_artists", "Artists")})
        {
            Item it; it.id = a.first; it.title = a.second; it.sub = "Your YouTube Music library"; it.folder = true; lib.items.push_back(it);
        }
        nav_[kLibrary].push_back(lib);
        Page srch; srch.title = "Search"; srch.loaded = true; nav_[kSearch].push_back(srch);
        loader_ = std::thread([this] { loader_main(); });
    }
    ~Pyms() override
    {
        quit_ = true;
        cv_.notify_all();
        psplay::ms::yt_login_cancel() = true;
        if (loader_.joinable()) loader_.join();
        if (opener_.joinable()) opener_.join();
        if (login_.joinable()) login_.join();
        if (chan_thr_.joinable()) chan_thr_.join();
        if (up_thr_.joinable()) up_thr_.join();
        if (sugg_thr_.joinable()) sugg_thr_.join();
        if (thumb_thr_.joinable()) thumb_thr_.join();
        if (ime_active_) pp_ime_abort();
        player_.close();
    }
    const app::ConceptInfo &info() const override
    {
        static const app::ConceptInfo kInfo{"pyms", "PYMS", "YouTube Music and YouTube, one player", "src/concepts/pyms.cpp",
                                            audio::SoundSet::glass, Color::rgb(0xff3b5c), {}};
        return kInfo;
    }
    void update(const InputFrame &in, float dt, app::Feedback &fb) override;
    void draw(app::Frame &frame) const override;

  private:
    app::Context &context_;
    int sec_ = kHome;
    std::vector<Page> nav_[kSecCount];
    // background loading of lists
    struct Job { int sec; std::size_t depth; std::string node; };
    std::mutex mx_;
    std::condition_variable cv_;
    std::vector<Job> jobs_;
    std::thread loader_, opener_, login_;
    std::atomic<bool> quit_{false};
    // the one player
    mutable psplay::VideoPlayer player_;
    bool attached_ = false;
    std::vector<Item> queue_;
    int qpos_ = -1;
    bool cur_video_ = false, full_video_ = false;
    std::atomic<int> opening_{0}; // 0 idle, 1 resolving/opening, 2 failed
    std::string play_err_;
    mutable std::uint32_t vtex_ = 0;
    mutable int vw_ = 0, vh_ = 0;
    mutable std::vector<unsigned char> rgba_;
    int pip_style_ = 0, pip_corner_ = 3; // 0 = the bottom bar, 1 = a window
    int ptab_ = 0;                       // Playing: 0 up next, 1 video
    // search
    bool kbd_open_ = false;
    std::string query_;
    int skind_ = 0; // tracks, albums, playlists, videos
    ui::Keyboard kbd_;
    // options menu
    bool opt_open_ = false;
    int opt_sel_ = 0;
    // settings and sign-in
    int set_sel_ = 0;
    std::atomic<int> login_state_{0}; // 0 none, 1 waiting for the code, 2 code shown, 3 done, 4 failed
    std::string login_code_, login_url_, login_err_;
    bool login_music_ = true;
    float clock_ = 0.0f, note_t_ = 0.0f;
    std::string note_;
    // YouTube: the chips of Videos, your channel, the uploads, the video info
    int chip_ = 0, video_from_ = kVideos;
    bool chip_focus_ = false, info_open_ = false;
    std::mutex cmx_;
    std::string chan_title_, chan_subs_, chan_count_, chan_err_;
    std::atomic<int> chan_state_{0}; // 0 none, 1 loading, 2 ready, 3 failed
    std::thread chan_thr_, up_thr_;
    struct LocalFile { std::string path, name; long long size = 0; };
    std::vector<LocalFile> files_;
    int file_sel_ = 0, privacy_ = 0;
    std::atomic<int> up_state_{0}; // 0 idle, 1 uploading, 2 done, 3 failed
    std::atomic<long long> up_done_{0};
    long long up_total_ = 0;
    std::string up_msg_;
    // the system keyboard, and the suggested videos (YouTube's "next" list) under the playing video
    bool ime_active_ = false, kind_focus_ = false;
    std::mutex smx_;
    std::vector<Item> sugg_;
    std::thread sugg_thr_;
    bool sugg_open_ = false;
    int sugg_sel_ = 0;
    void open_search();
    // the upload form: title, description, tags, privacy, category, made for kids, the thumbnail
    bool form_open_ = false, up_kids_ = false;
    int form_sel_ = 0, up_cat_ = 0, thumb_mode_ = 0, image_sel_ = 0, ime_field_ = -1;
    std::string up_title_, up_desc_, up_tags_;
    std::vector<LocalFile> images_;
    std::mutex tmx_;
    std::vector<unsigned char> thumb_rgb_;
    int thumb_w_ = 0, thumb_h_ = 0, src_w_ = 0, src_h_ = 0;
    double up_dur_ = 0.0;
    std::atomic<int> thumb_state_{0}; // 0 none, 1 grabbing, 2 ready, 3 failed
    mutable bool thumb_dirty_ = false;
    mutable std::uint32_t thumb_tex_ = 0;
    std::thread thumb_thr_;
    void open_form();
    void grab_thumb();
    void edit_field(int field);
    void draw_form(gfx::DrawList &l) const;
    void fetch_suggestions(const std::string &video_id);
    void draw_suggestions(gfx::DrawList &l) const;
    void open_chip(int c);
    void load_channel();
    void scan_files();
    void start_upload();
    void draw_upload(gfx::DrawList &l) const;
    void draw_info(gfx::DrawList &l) const;

    void notify(const std::string &s) { note_ = s; note_t_ = 3.0f; }
    void open_page(int sec, const std::string &node, const std::string &title)
    {
        Page p; p.node = node; p.title = title; p.loading = true;
        std::lock_guard<std::mutex> lk(mx_);
        nav_[sec].push_back(p);
        jobs_.push_back({sec, nav_[sec].size() - 1, node});
        cv_.notify_all();
    }
    void loader_main();
    void run_search();
    void play_list(const std::vector<Item> &items, int index);
    void start_current();
    void step(int d) { if (queue_.empty()) return; const int n = static_cast<int>(queue_.size()); qpos_ = std::clamp(qpos_ + d, 0, n - 1); start_current(); }
    void sign_in(bool music);
    void save_pip_style() { if (FILE *f = std::fopen("/data/pyms/config/pip_style.txt", "wb")) { std::fprintf(f, "%d\n", pip_style_); std::fclose(f); } }
    const Item *current() const { return qpos_ >= 0 && qpos_ < static_cast<int>(queue_.size()) ? &queue_[static_cast<std::size_t>(qpos_)] : nullptr; }
    // drawing
    void draw_rail(gfx::DrawList &l) const;
    void draw_list(gfx::DrawList &l, const Page &p, bool grid) const;
    void draw_playing(gfx::DrawList &l) const;
    void draw_settings(gfx::DrawList &l) const;
    void draw_bar(gfx::DrawList &l) const;
    void draw_video_full(gfx::DrawList &l) const;
    void draw_pip(gfx::DrawList &l) const;
    void draw_options(gfx::DrawList &l) const;
    void draw_hints(gfx::DrawList &l, const std::vector<std::pair<const char *, const char *>> &h) const;
    void upload_frame() const;
    void cover(gfx::DrawList &l, const std::string &url, Rect r, float radius, bool hd = false) const;
};

void Pyms::loader_main()
{
    while (!quit_)
    {
        Job j;
        {
            std::unique_lock<std::mutex> lk(mx_);
            cv_.wait(lk, [this] { return quit_ || !jobs_.empty(); });
            if (quit_) return;
            j = jobs_.front();
            jobs_.erase(jobs_.begin());
        }
        std::vector<Item> items;
        std::string err;
        bool ok;
        if (j.node == "ytsubs:") ok = subs_list(items, err);
        else if (j.node.rfind("ytch:UC", 0) == 0)
        {   // a channel: its uploads playlist is UU + the rest of the channel id
            psplay::ms::Account a; a.kind = "youtube";
            ok = psplay::ms::yt_list(a, "yt:b:VLUU" + j.node.substr(7), items, err);
        }
        else if (j.sec == kVideos || (j.sec == kSearch && j.node.rfind("yt", 0) == 0 && j.node.rfind("ytm", 0) != 0))
        {
            psplay::ms::Account a; a.kind = "youtube";
            ok = psplay::ms::yt_list(a, j.node, items, err);
        }
        else ok = psplay::ms::ytm_list(j.node, items, err);
        if (j.sec == kHome && j.node.empty() && !psplay::ms::ytm_bearer().empty())
        {   // your liked songs on YouTube Music, first
            Item liked; liked.id = "ytm:b:FEmusic_liked_videos"; liked.title = "Songs you like"; liked.sub = "YouTube Music  \xC2\xB7  your likes"; liked.folder = true;
            items.insert(items.begin(), liked);
        }
        std::lock_guard<std::mutex> lk(mx_);
        if (j.depth < nav_[j.sec].size() && nav_[j.sec][j.depth].node == j.node)
        {
            Page &p = nav_[j.sec][j.depth];
            p.items = std::move(items); p.loading = false; p.loaded = true; p.err = ok ? std::string() : err; p.sel = 0;
        }
    }
}

void Pyms::run_search()
{
    if (query_.empty()) return;
    static const char *kPre[] = {"ytms:q:", "ytma:q:", "ytmp:q:", "yt:q:"};
    static const char *kWhat[] = {"Songs", "Albums", "Playlists", "Videos"};
    { std::lock_guard<std::mutex> lk(mx_); nav_[kSearch].resize(1); }
    open_page(kSearch, std::string(kPre[skind_]) + query_, std::string(kWhat[skind_]) + ": " + query_);
}

void Pyms::play_list(const std::vector<Item> &items, int index)
{
    queue_.clear();
    int pos = 0;
    for (int i = 0; i < static_cast<int>(items.size()); ++i)
    {
        const Item &it = items[static_cast<std::size_t>(i)];
        if (it.folder && !is_video_item(it)) continue;
        if (i == index) pos = static_cast<int>(queue_.size());
        queue_.push_back(it);
    }
    if (queue_.empty()) return;
    qpos_ = pos;
    start_current();
}

void Pyms::start_current()
{
    const Item *it = current();
    if (!it) return;
    if (opener_.joinable()) opener_.join();
    cur_video_ = is_video_item(*it);
    full_video_ = cur_video_;
    ptab_ = cur_video_ ? 1 : 0;
    vw_ = vh_ = 0;
    opening_ = 1;
    player_.close();
    if (!attached_ && context_.mixer)
    {   // the player's sound goes to the mixer's slot 1, as in PS Play
        if (!context_.mixer->swap_stream(1, &player_.ring_)) context_.mixer->attach_stream(1, &player_.ring_);
        context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
        attached_ = true;
    }
    const Item copy = *it;
    sugg_open_ = false;
    sugg_sel_ = 0;
    if (cur_video_ && copy.id.rfind("yt:v:", 0) == 0) fetch_suggestions(copy.id.substr(5));
    opener_ = std::thread([this, copy] {
        std::string err, url, play = copy.play;
        if (play.empty() && copy.id.rfind("yt:v:", 0) == 0)
        {   // a video: its player page lists the playable streams, the first is the best for the quality setting
            std::vector<Item> v;
            if (psplay::ms::yt_player(copy.id.substr(5), v, err))
                for (const auto &x : v) if (!x.play.empty()) { play = x.play; break; }
        }
        if (!play.empty()) url = psplay::ms::ms_any_resolve(play, err);
        if (url.empty() || !player_.open(url)) { play_err_ = err.empty() ? player_.error() : err; opening_ = 2; return; }
        opening_ = 0;
    });
}

void Pyms::sign_in(bool music)
{
    if (login_.joinable()) { psplay::ms::yt_login_cancel() = true; login_.join(); }
    login_music_ = music;
    login_state_ = 1;
    login_code_.clear(); login_url_.clear(); login_err_.clear();
    login_ = std::thread([this, music] {
        std::string err;
        const bool ok = psplay::ms::yt_device_login([this](const std::string &code, const std::string &url) { login_code_ = code; login_url_ = url; login_state_ = 2; }, err, music);
        login_err_ = err;
        login_state_ = ok ? 3 : 4;
    });
}

void Pyms::update(const InputFrame &in, float dt, app::Feedback &fb)
{
    clock_ += dt;
    if (note_t_ > 0) note_t_ -= dt;
    psplay::CoverCache::get().pump(3);
    kbd_.update(dt);
    // the end of a song or video: the next one
    if (opening_ == 0 && qpos_ >= 0 && player_.eof())
    {
        if (qpos_ + 1 >= static_cast<int>(queue_.size()) && cur_video_)
        {   // autoplay: the first suggested video
            std::lock_guard<std::mutex> lk(smx_);
            if (!sugg_.empty()) queue_.push_back(sugg_.front());
        }
        if (qpos_ + 1 < static_cast<int>(queue_.size())) step(1);
    }
    if (opening_ == 2) { notify("Could not play it: " + cut(play_err_, 60)); opening_ = 3; }
    if (ime_active_)
    {
        char buf[1024] = {};
        const int r = pp_ime_poll(buf, sizeof buf);
        if (r == 0) return;
        ime_active_ = false;
        const int field = ime_field_;
        ime_field_ = -1;
        if (r != 1) return;
        if (field == 0) { if (buf[0]) up_title_ = buf; }
        else if (field == 1) up_desc_ = buf;
        else if (field == 2) up_tags_ = buf;
        else if (buf[0]) { query_ = buf; run_search(); }
        return;
    }
    // sign-in overlay
    if (login_state_ == 1 || login_state_ == 2)
    {
        if (in.is_pressed(Action::back)) { psplay::ms::yt_login_cancel() = true; login_state_ = 0; fb.play(audio::Cue::modal_close, 0.8f); }
        return;
    }
    if (login_state_ == 3) { notify(login_music_ ? "Signed in to YouTube Music" : "Signed in to YouTube"); login_state_ = 0; }
    if (login_state_ == 4) { notify("Sign-in failed: " + cut(login_err_, 50)); login_state_ = 0; }
    if (kbd_open_)
    {
        if (in.is_pressed(Action::back) && query_.empty()) { kbd_open_ = false; return; }
        if (in.is_pressed(Action::page_next)) skind_ = (skind_ + 1) % 4;
        if (in.is_pressed(Action::page_prev)) skind_ = (skind_ + 3) % 4;
        kbd_.handle(in, fb);
        return;
    }
    // the YouTube options menu
    if (opt_open_)
    {
        const int n = 5;
        if (in.is_pressed(Action::back) || in.is_pressed(Action::menu)) { opt_open_ = false; fb.play(audio::Cue::modal_close, 0.8f); return; }
        if (in.is_pressed(Action::down)) opt_sel_ = (opt_sel_ + 1) % n;
        if (in.is_pressed(Action::up)) opt_sel_ = (opt_sel_ + n - 1) % n;
        const int d = in.is_pressed(Action::right) ? 1 : in.is_pressed(Action::left) ? -1 : 0;
        if (d && opt_sel_ == 0)
        {
            static const double kSp[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};
            int k = 2; for (int i = 0; i < 6; ++i) if (std::fabs(kSp[i] - player_.speed()) < 0.01) k = i;
            k = std::clamp(k + d, 0, 5); player_.set_speed(kSp[k]);
        }
        if (d && opt_sel_ == 1)
        {
            static const int kQ[] = {480, 720, 1080, 1440, 2160};
            int k = 2; const int cur = psplay::ms::yt_max_height(); for (int i = 0; i < 5; ++i) if (kQ[i] == cur) k = i;
            k = std::clamp(k + d, 0, 4);
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/yt_quality.txt"), "wb")) { std::fprintf(f, "%d\n", kQ[k]); std::fclose(f); }
        }
        if (d && opt_sel_ == 2) { pip_style_ = pip_style_ ? 0 : 1; save_pip_style(); }
        if (in.is_pressed(Action::confirm))
        {
            if (opt_sel_ == 3) { player_.close(); queue_.clear(); qpos_ = -1; full_video_ = false; opt_open_ = false; }
            else if (opt_sel_ == 4) { opt_open_ = false; }
            fb.play(audio::Cue::select, 0.8f);
        }
        return;
    }
    // global
    if (in.is_pressed(Action::menu)) { opt_open_ = true; opt_sel_ = 0; fb.play(audio::Cue::modal_open, 0.8f); return; }
    if (in.is_pressed(Action::jump_next)) { step(1); return; }
    if (in.is_pressed(Action::jump_prev)) { if (player_.position() > 5.0) player_.seek_to(0.0); else step(-1); return; }
    if (cur_video_ && in.is_pressed(Action::touch)) { full_video_ = !full_video_; fb.play(audio::Cue::select, 0.7f); return; }
    if (cur_video_ && pip_style_ == 1 && !full_video_ && in.is_pressed(Action::r3)) { pip_corner_ = (pip_corner_ + 1) % 4; return; }
    // the video, full screen
    if (cur_video_ && full_video_ && sugg_open_)
    {   // the suggested videos under the player: the video keeps playing
        int n;
        { std::lock_guard<std::mutex> lk(smx_); n = static_cast<int>(sugg_.size()); }
        if (in.is_pressed(Action::right) && n) sugg_sel_ = std::min(sugg_sel_ + 1, n - 1);
        if (in.is_pressed(Action::left)) sugg_sel_ = std::max(sugg_sel_ - 1, 0);
        if (in.is_pressed(Action::up) || in.is_pressed(Action::back)) { sugg_open_ = false; fb.play(audio::Cue::modal_close, 0.6f); }
        if (in.is_pressed(Action::confirm) && n)
        {
            Item pick;
            { std::lock_guard<std::mutex> lk(smx_); pick = sugg_[static_cast<std::size_t>(std::clamp(sugg_sel_, 0, n - 1))]; }
            queue_.insert(queue_.begin() + (qpos_ + 1), pick);
            step(1);
            fb.play(audio::Cue::select, 0.8f);
        }
        return;
    }
    if (cur_video_ && full_video_)
    {
        if (in.is_pressed(Action::down)) { sugg_open_ = true; info_open_ = false; fb.play(audio::Cue::modal_open, 0.6f); return; }
        if (in.is_pressed(Action::confirm)) player_.set_paused(!player_.paused());
        if (in.is_pressed(Action::right)) player_.seek_rel(10.0);
        if (in.is_pressed(Action::left)) player_.seek_rel(-10.0);
        if (in.is_pressed(Action::north)) { info_open_ = !info_open_; fb.play(audio::Cue::select, 0.6f); }
        if (in.is_pressed(Action::back))
        {
            if (info_open_) info_open_ = false;
            else { full_video_ = false; sec_ = video_from_; fb.play(audio::Cue::modal_close, 0.7f); } // back to the grid, the video goes on small
        }
        return;
    }
    if (in.is_pressed(Action::west)) { open_search(); fb.play(audio::Cue::modal_open, 0.8f); return; }
    // sections: L1/R1 (in Playing they switch its tabs)
    if (sec_ == kPlaying && (in.is_pressed(Action::page_next) || in.is_pressed(Action::page_prev))) { ptab_ = ptab_ ? 0 : 1; return; }
    if (in.is_pressed(Action::page_next)) { sec_ = (sec_ + 1) % kSecCount; fb.play(audio::Cue::select, 0.5f); return; }
    if (in.is_pressed(Action::page_prev)) { sec_ = (sec_ + kSecCount - 1) % kSecCount; fb.play(audio::Cue::select, 0.5f); return; }
    if (sec_ == kPlaying)
    {
        if (in.is_pressed(Action::confirm)) player_.set_paused(!player_.paused());
        if (in.is_pressed(Action::right)) player_.seek_rel(10.0);
        if (in.is_pressed(Action::left)) player_.seek_rel(-10.0);
        if (ptab_ == 1 && cur_video_ && in.is_pressed(Action::north)) full_video_ = true;
        return;
    }
    if (sec_ == kSettings)
    {
        if (in.is_pressed(Action::down)) set_sel_ = std::min(set_sel_ + 1, 3);
        if (in.is_pressed(Action::up)) set_sel_ = std::max(set_sel_ - 1, 0);
        if (in.is_pressed(Action::confirm))
        {
            if (set_sel_ == 0) sign_in(true);
            else if (set_sel_ == 1) sign_in(false);
            else if (set_sel_ == 2) { psplay::ms::ytm_sign_out(); psplay::ms::yt_sign_out(); notify("Signed out of both accounts"); }
            else { pip_style_ = pip_style_ ? 0 : 1; save_pip_style(); }
            fb.play(audio::Cue::select, 0.8f);
        }
        return;
    }
    if (sec_ == kVideos && chip_ == kChipUpload && form_open_)
    {   // the upload form
        const int nrow = 9;
        if (in.is_pressed(Action::back)) { form_open_ = false; fb.play(audio::Cue::modal_close, 0.6f); return; }
        if (in.is_pressed(Action::down)) form_sel_ = std::min(form_sel_ + 1, nrow - 1);
        if (in.is_pressed(Action::up)) form_sel_ = std::max(form_sel_ - 1, 0);
        const int d = in.is_pressed(Action::right) ? 1 : in.is_pressed(Action::left) ? -1 : 0;
        if (d && form_sel_ == 3) privacy_ = (privacy_ + 3 + d) % 3;
        if (d && form_sel_ == 4) up_cat_ = (up_cat_ + 14 + d) % 14;
        if (d && form_sel_ == 5) up_kids_ = !up_kids_;
        if (d && form_sel_ == 6) { thumb_mode_ = (thumb_mode_ + 5 + d) % 5; if (thumb_mode_ >= 1 && thumb_mode_ <= 3) grab_thumb(); }
        if (in.is_pressed(Action::confirm))
        {
            fb.play(audio::Cue::select, 0.8f);
            if (form_sel_ <= 2) edit_field(form_sel_);
            else if (form_sel_ == 6 && thumb_mode_ == 4 && !images_.empty()) image_sel_ = (image_sel_ + 1) % static_cast<int>(images_.size());
            else if (form_sel_ == 8 && up_state_ != 1) start_upload();
        }
        return;
    }
    if (sec_ == kVideos && chip_ == kChipUpload && !chip_focus_)
    {   // the upload page
        const int nf = static_cast<int>(files_.size());
        if (in.is_pressed(Action::up)) { if (file_sel_ == 0) chip_focus_ = true; else --file_sel_; }
        if (in.is_pressed(Action::down) && nf) file_sel_ = std::min(file_sel_ + 1, nf - 1);
        if (in.is_pressed(Action::north)) privacy_ = (privacy_ + 1) % 3;
        if (in.is_pressed(Action::confirm) && nf && up_state_ != 1) { open_form(); fb.play(audio::Cue::modal_open, 0.8f); }
        return;
    }
    if (sec_ == kSearch && kind_focus_)
    {
        if (in.is_pressed(Action::right)) skind_ = std::min(skind_ + 1, 3);
        if (in.is_pressed(Action::left)) skind_ = std::max(skind_ - 1, 0);
        if (in.is_pressed(Action::confirm)) { kind_focus_ = false; if (query_.empty()) open_search(); else run_search(); fb.play(audio::Cue::select, 0.8f); }
        if (in.is_pressed(Action::down) || in.is_pressed(Action::back)) kind_focus_ = false;
        return;
    }
    if (sec_ == kVideos && chip_focus_)
    {
        if (in.is_pressed(Action::right)) chip_ = std::min(chip_ + 1, kChipCount - 1);
        if (in.is_pressed(Action::left)) chip_ = std::max(chip_ - 1, 0);
        if (in.is_pressed(Action::confirm)) { open_chip(chip_); chip_focus_ = false; fb.play(audio::Cue::select, 0.8f); }
        if (in.is_pressed(Action::down) || in.is_pressed(Action::back)) chip_focus_ = false;
        return;
    }
    // a list (Home, Videos, Library, Search)
    std::lock_guard<std::mutex> lk(mx_);
    auto &st = nav_[sec_];
    if (st.empty()) return;
    Page &p = st.back();
    const int n = static_cast<int>(p.items.size());
    const bool grid = (sec_ == kVideos && p.node != "ytsubs:") || (sec_ == kSearch && skind_ == 3); // channels: a list
    const int cols = grid ? 4 : 1;
    if (n)
    {
        if (in.is_pressed(Action::down)) p.sel = std::min(p.sel + cols, n - 1);
        if (in.is_pressed(Action::up))
        {
            if (sec_ == kVideos && st.size() == 1 && p.sel < cols) chip_focus_ = true;
            else if (sec_ == kSearch && p.sel < cols) kind_focus_ = true;
            else p.sel = std::max(p.sel - cols, 0);
        }
        if (grid && in.is_pressed(Action::right)) p.sel = std::min(p.sel + 1, n - 1);
        if (grid && in.is_pressed(Action::left)) p.sel = std::max(p.sel - 1, 0);
    }
    if (!n && sec_ == kVideos && in.is_pressed(Action::up)) chip_focus_ = true;
    if (!n && sec_ == kSearch && in.is_pressed(Action::up)) kind_focus_ = true;
    if (in.is_pressed(Action::back) && st.size() > 1) { st.pop_back(); fb.play(audio::Cue::modal_close, 0.6f); return; }
    if (in.is_pressed(Action::confirm) && n)
    {
        const Item it = p.items[static_cast<std::size_t>(p.sel)];
        fb.play(audio::Cue::select, 0.8f);
        if (it.id == "ytms:search" || it.id == "ytma:search" || it.id == "ytmp:search")
        {   // the search entries of the YouTube Music root
            skind_ = it.id[3] == 's' ? 0 : it.id[3] == 'a' ? 1 : 2;
            mx_.unlock();
            open_search();
            mx_.lock();
            return;
        }
        if (it.folder && !is_video_item(it))
        {
            Page np; np.node = it.id.empty() ? it.play : it.id; np.title = it.title; np.loading = true;
            st.push_back(np);
            jobs_.push_back({sec_, st.size() - 1, np.node});
            cv_.notify_all();
            return;
        }
        const std::vector<Item> items = p.items;
        const int sel = p.sel;
        video_from_ = sec_;
        mx_.unlock();
        play_list(items, sel);
        mx_.lock();
        if (!cur_video_) sec_ = kPlaying;
    }
    if (in.is_pressed(Action::north) && n) notify("Likes arrive with the next update");
}


// ------------------------------------------------------------------ YouTube: the chips, your channel, uploads
std::string json_esc(const std::string &v)
{
    std::string o;
    for (char c : v) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if (static_cast<unsigned char>(c) >= 0x20) o += c; }
    return o;
}
std::string api_error(const std::string &body)
{
    std::string m;
    if (cJSON *j = cJSON_Parse(body.c_str()))
    {
        const cJSON *e = cJSON_GetObjectItemCaseSensitive(j, "error");
        const cJSON *msg = e ? cJSON_GetObjectItemCaseSensitive(e, "message") : nullptr;
        if (cJSON_IsString(msg)) m = msg->valuestring;
        cJSON_Delete(j);
    }
    return m.empty() ? body.substr(0, 120) : m;
}

void Pyms::open_search()
{   // the PS5's own keyboard; the app's keyboard only if the system one does not open
    static const char *kWhat[] = {"Search songs", "Search albums", "Search playlists", "Search videos"};
    sec_ = kSearch;
    if (pp_ime_open(kWhat[skind_], query_.c_str(), 256, 0) == 0) { ime_active_ = true; return; }
    query_.clear();
    kbd_open_ = true;
    kbd_.enter();
}
void Pyms::fetch_suggestions(const std::string &video_id)
{
    if (sugg_thr_.joinable()) sugg_thr_.join();
    { std::lock_guard<std::mutex> lk(smx_); sugg_.clear(); }
    sugg_thr_ = std::thread([this, video_id] {
        std::vector<Item> v;
        std::string err;
        psplay::ms::yt_related(video_id, v, err);
        std::vector<Item> keep;
        for (const auto &x : v) if (is_video_item(x)) keep.push_back(x);
        std::lock_guard<std::mutex> lk(smx_);
        sugg_ = std::move(keep);
    });
}
void Pyms::draw_suggestions(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    std::vector<Item> v;
    { std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(smx_)); v = sugg_; }
    l.gradient_rect({0, 560, 1920, 440}, 0, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.92f));
    ui::text(l, f.title.font ? f.title : f.semibold, "SUGGESTED", 80, 668, 34, kAccL);
    if (v.empty()) { ui::text(l, f.regular, "Looking for suggestions...", 80, 720, 20, kSub); return; }
    const int n = static_cast<int>(v.size()), sel = std::clamp(sugg_sel_, 0, n - 1), first = std::max(0, std::min(sel - 1, n - 5));
    for (int k = first; k < n && k < first + 5; ++k)
    {
        const Item &it = v[static_cast<std::size_t>(k)];
        const float x0 = 80 + (k - first) * 360.0f, y0 = 690;
        if (k == sel) l.bordered_rect({x0 - 8, y0 - 8, 340, 296}, 18, kWhite.with_alpha(0.10f), 3, kWhite);
        cover(l, it.image, {x0, y0, 324, 182}, 12);
        const Meta m = meta(it);
        if (!m.duration.empty())
        {
            const float bw = 16.0f + m.duration.size() * 9.5f;
            l.rounded_rect({x0 + 316 - bw, y0 + 148, bw, 26}, 6, m.duration == "LIVE" ? kAcc : Color::rgb(0x000000, 0.78f));
            ui::text(l, f.semibold, m.duration, x0 + 316 - bw / 2, y0 + 167, 15, kWhite, gfx::Align::center);
        }
        ui::text(l, f.semibold, cut(it.title, 32), x0, y0 + 214, 18, kWhite);
        ui::text(l, f.regular, cut(m.channel, 36), x0, y0 + 240, 15, kSub);
        std::string vw = m.views;
        if (!m.when.empty()) vw += (vw.empty() ? "" : "  \xC2\xB7  ") + m.when;
        ui::text(l, f.regular, cut(vw, 40), x0, y0 + 262, 14, kDim);
    }
}

void Pyms::open_chip(int c)
{
    chip_ = c;
    { std::lock_guard<std::mutex> lk(mx_); nav_[kVideos].clear(); }
    form_open_ = false;
    if (c < kChipChannel) { open_page(kVideos, kChipNode[c], kChips[c]); return; }
    if (c == kChipChannel) { load_channel(); return; }
    scan_files();
    std::lock_guard<std::mutex> lk(mx_);
    Page pg; pg.title = "Upload"; pg.loaded = true; nav_[kVideos].push_back(pg);
}
void Pyms::load_channel()
{
    { std::lock_guard<std::mutex> lk(mx_); Page pg; pg.title = "Your channel"; pg.node = "chan:"; pg.loading = true; nav_[kVideos].push_back(pg); }
    if (chan_thr_.joinable()) chan_thr_.join();
    chan_state_ = 1;
    chan_thr_ = std::thread([this] {
        std::string body, uploads, err;
        const std::string tok = psplay::ms::yt_bearer();
        if (tok.empty()) err = "Sign in to YouTube first: Settings, YouTube account";
        else
        {   // the YouTube Data API: your channel, its numbers and the playlist of your uploads
            const int st = psplay::https_request_fwd(psplay::split_url("https://www.googleapis.com/youtube/v3/channels?part=snippet,statistics,contentDetails&mine=true"),
                                                     "GET", "Authorization: Bearer " + tok + "\r\n", "", body, 1 << 20);
            cJSON *j = st == 200 ? cJSON_Parse(body.c_str()) : nullptr;
            const cJSON *items = j ? cJSON_GetObjectItemCaseSensitive(j, "items") : nullptr;
            const cJSON *c = cJSON_IsArray(items) ? cJSON_GetArrayItem(items, 0) : nullptr;
            if (c)
            {
                auto str = [](const cJSON *o, const char *k) { const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : nullptr; return cJSON_IsString(v) ? std::string(v->valuestring) : std::string(); };
                const cJSON *sn = cJSON_GetObjectItemCaseSensitive(c, "snippet"), *stt = cJSON_GetObjectItemCaseSensitive(c, "statistics");
                const cJSON *cd = cJSON_GetObjectItemCaseSensitive(c, "contentDetails");
                const cJSON *rp = cd ? cJSON_GetObjectItemCaseSensitive(cd, "relatedPlaylists") : nullptr;
                std::lock_guard<std::mutex> lk(cmx_);
                chan_title_ = str(sn, "title"); chan_subs_ = str(stt, "subscriberCount"); chan_count_ = str(stt, "videoCount");
                uploads = str(rp, "uploads");
            }
            else err = st == 200 ? "This account has no YouTube channel yet" : "YouTube did not answer (HTTP " + std::to_string(st) + "): " + api_error(body);
            if (j) cJSON_Delete(j);
        }
        std::lock_guard<std::mutex> lk(mx_);
        for (auto &pg : nav_[kVideos])
            if (pg.node == "chan:")
            {
                if (uploads.empty()) { pg.loading = false; pg.loaded = true; pg.err = err; chan_state_ = 3; }
                else { pg.node = "yt:b:VL" + uploads; pg.title = "Your videos"; jobs_.push_back({kVideos, 0, pg.node}); cv_.notify_all(); chan_state_ = 2; }
            }
    });
}
void Pyms::scan_files()
{
    files_.clear();
    file_sel_ = 0;
    ::mkdir("/data/pyms/upload", 0777);
    std::function<void(const std::string &, int)> walk = [&](const std::string &dir, int depth) {
        DIR *d = ::opendir(dir.c_str());
        if (!d) return;
        while (dirent *e = ::readdir(d))
        {
            const std::string n = e->d_name;
            if (n == "." || n == "..") continue;
            const std::string path = dir + "/" + n;
            struct stat st;
            if (::stat(path.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) { if (depth > 0) walk(path, depth - 1); continue; }
            std::string ext = n.size() > 4 ? n.substr(n.rfind('.') == std::string::npos ? n.size() : n.rfind('.')) : std::string();
            for (auto &ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (ext == ".mp4" || ext == ".webm" || ext == ".mov" || ext == ".mkv" || ext == ".m4v")
                files_.push_back({path, n, static_cast<long long>(st.st_size)});
        }
        ::closedir(d);
    };
    walk("/data/pyms/upload", 1);
    walk("/user/av_contents/video", 3);   // the PS5's own captures
    for (const char *u : {"/mnt/usb0", "/mnt/usb1"}) walk(u, 1);
}
bool subs_list(std::vector<Item> &out, std::string &err)
{
    const std::string tok = psplay::ms::yt_bearer();
    if (tok.empty()) { err = "Sign in to YouTube first: Settings, YouTube account"; return false; }
    std::string page;
    for (int n = 0; n < 4; ++n)
    {   // up to 200 channels, in alphabetical order
        std::string body;
        const int st = psplay::https_request_fwd(psplay::split_url("https://www.googleapis.com/youtube/v3/subscriptions?part=snippet&mine=true&maxResults=50&order=alphabetical" +
                                                                   (page.empty() ? std::string() : "&pageToken=" + page)), "GET", "Authorization: Bearer " + tok + "\r\n", "", body, 2 << 20);
        cJSON *j = st == 200 ? cJSON_Parse(body.c_str()) : nullptr;
        if (!j) { if (out.empty()) err = "YouTube did not answer (HTTP " + std::to_string(st) + "): " + api_error(body); break; }
        const cJSON *items = cJSON_GetObjectItemCaseSensitive(j, "items");
        for (int k = 0; cJSON_IsArray(items) && k < cJSON_GetArraySize(items); ++k)
        {
            const cJSON *sn = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(items, k), "snippet");
            const cJSON *rid = sn ? cJSON_GetObjectItemCaseSensitive(sn, "resourceId") : nullptr;
            const cJSON *cid = rid ? cJSON_GetObjectItemCaseSensitive(rid, "channelId") : nullptr, *tt = sn ? cJSON_GetObjectItemCaseSensitive(sn, "title") : nullptr;
            const cJSON *th = sn ? cJSON_GetObjectItemCaseSensitive(sn, "thumbnails") : nullptr, *md = th ? cJSON_GetObjectItemCaseSensitive(th, "medium") : nullptr;
            const cJSON *url = md ? cJSON_GetObjectItemCaseSensitive(md, "url") : nullptr;
            if (!cJSON_IsString(cid)) continue;
            Item it; it.id = std::string("ytch:") + cid->valuestring; it.title = cJSON_IsString(tt) ? tt->valuestring : "Channel";
            it.sub = "Subscribed  \xC2\xB7  its videos"; it.image = cJSON_IsString(url) ? url->valuestring : ""; it.folder = true;
            out.push_back(it);
        }
        const cJSON *nx = cJSON_GetObjectItemCaseSensitive(j, "nextPageToken");
        page = cJSON_IsString(nx) ? nx->valuestring : "";
        cJSON_Delete(j);
        if (page.empty()) break;
    }
    if (out.empty() && err.empty()) err = "You are not subscribed to any channel yet";
    return !out.empty();
}
void Pyms::open_form()
{
    if (file_sel_ < 0 || file_sel_ >= static_cast<int>(files_.size())) return;
    const LocalFile &f = files_[static_cast<std::size_t>(file_sel_)];
    up_title_ = f.name.rfind('.') != std::string::npos ? f.name.substr(0, f.name.rfind('.')) : f.name;
    up_desc_.clear(); up_tags_.clear();
    up_cat_ = 0; up_kids_ = false; thumb_mode_ = 0; form_sel_ = 0; image_sel_ = 0;
    up_dur_ = 0.0;
    { std::lock_guard<std::mutex> lk(tmx_); thumb_rgb_.clear(); thumb_w_ = thumb_h_ = src_w_ = src_h_ = 0; }
    images_.clear();
    for (const char *dir : {"/data/pyms/upload", "/mnt/usb0", "/mnt/usb1"})
        if (DIR *d = ::opendir(dir))
        {
            while (dirent *e = ::readdir(d))
            {
                std::string n = e->d_name, low = n;
                for (auto &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const auto ends = [&](const char *x) { const std::size_t k = std::strlen(x); return low.size() > k && low.compare(low.size() - k, k, x) == 0; };
                struct stat st;
                const std::string path = std::string(dir) + "/" + n;
                if ((ends(".jpg") || ends(".jpeg") || ends(".png")) && ::stat(path.c_str(), &st) == 0) images_.push_back({path, n, static_cast<long long>(st.st_size)});
            }
            ::closedir(d);
        }
    form_open_ = true;
    grab_thumb(); // also measures the length and the size of the video
}
void Pyms::grab_thumb()
{
    if (file_sel_ < 0 || file_sel_ >= static_cast<int>(files_.size())) return;
    if (thumb_thr_.joinable()) thumb_thr_.join();
    static const double kAt[] = {0.5, 0.25, 0.5, 0.75, 0.5};
    const std::string path = files_[static_cast<std::size_t>(file_sel_)].path;
    const double frac = kAt[std::clamp(thumb_mode_, 0, 4)];
    thumb_state_ = 1;
    thumb_thr_ = std::thread([this, path, frac] {
        std::vector<unsigned char> rgb;
        int w = 0, h = 0, sw = 0, sh = 0;
        double dur = 0.0;
        const bool ok = grab_frame_at(path, frac, rgb, w, h, dur, sw, sh);
        std::lock_guard<std::mutex> lk(tmx_);
        up_dur_ = dur;
        if (sw > 0) { src_w_ = sw; src_h_ = sh; }
        if (ok) { thumb_rgb_ = std::move(rgb); thumb_w_ = w; thumb_h_ = h; thumb_dirty_ = true; }
        thumb_state_ = ok ? 2 : 3;
    });
}
void Pyms::edit_field(int field)
{
    static const char *kTitle[] = {"Video title", "Description", "Tags, separated by commas"};
    const std::string &cur = field == 0 ? up_title_ : field == 1 ? up_desc_ : up_tags_;
    if (pp_ime_open(kTitle[field], cur.c_str(), field == 1 ? 2000 : 100, 0) == 0) { ime_active_ = true; ime_field_ = field; }
    else notify("The PS5 keyboard did not open");
}
void Pyms::start_upload()
{
    if (file_sel_ < 0 || file_sel_ >= static_cast<int>(files_.size())) return;
    if (up_thr_.joinable()) up_thr_.join();
    const LocalFile f = files_[static_cast<std::size_t>(file_sel_)];
    const int priv = privacy_, cat = kCats[up_cat_].id, mode = thumb_mode_;
    const bool kids = up_kids_;
    const std::string title = up_title_.empty() ? f.name : up_title_, desc = up_desc_, tags = up_tags_;
    const std::string image = (mode == 4 && !images_.empty()) ? images_[static_cast<std::size_t>(image_sel_ % static_cast<int>(images_.size()))].path : std::string();
    std::vector<unsigned char> rgb;
    int tw = 0, th = 0;
    { std::lock_guard<std::mutex> lk(tmx_); if (mode >= 1 && mode <= 3) { rgb = thumb_rgb_; tw = thumb_w_; th = thumb_h_; } }
    up_total_ = f.size; up_done_ = 0; up_state_ = 1;
    { std::lock_guard<std::mutex> lk(cmx_); up_msg_ = "Starting the upload..."; }
    up_thr_ = std::thread([this, f, priv, cat, kids, title, desc, tags, image, rgb, tw, th, mode] {
        auto fail = [this](const std::string &m) { std::lock_guard<std::mutex> lk(cmx_); up_msg_ = m; up_state_ = 3; };
        const std::string tok = psplay::ms::yt_bearer();
        if (tok.empty()) { fail("Sign in to YouTube first: Settings, YouTube account"); return; }
        std::string tag_json;
        {   // "a, b, c" -> ["a","b","c"]
            std::string cur;
            for (std::size_t k = 0; k <= tags.size(); ++k)
            {
                if (k == tags.size() || tags[k] == ',')
                {
                    while (!cur.empty() && cur.front() == ' ') cur.erase(cur.begin());
                    while (!cur.empty() && cur.back() == ' ') cur.pop_back();
                    if (!cur.empty()) tag_json += (tag_json.empty() ? "\"" : ",\"") + json_esc(cur) + "\"";
                    cur.clear();
                }
                else cur += tags[k];
            }
        }
        const std::string meta_json = "{\"snippet\":{\"title\":\"" + json_esc(title) + "\",\"description\":\"" + json_esc(desc) + "\",\"categoryId\":\"" + std::to_string(cat) + "\"" +
                                      (tag_json.empty() ? std::string() : ",\"tags\":[" + tag_json + "]") + "},\"status\":{\"privacyStatus\":\"" + std::string(kPrivacy[priv]) +
                                      "\",\"selfDeclaredMadeForKids\":" + (kids ? "true" : "false") + "}}";
        std::string body;
        psplay::g_http_location[0] = 0;   // the resumable session comes back in the Location header (same thread)
        const int st = psplay::https_request_fwd(psplay::split_url("https://www.googleapis.com/upload/youtube/v3/videos?uploadType=resumable&part=snippet,status"), "POST",
                                                 "Authorization: Bearer " + tok + "\r\nContent-Type: application/json; charset=UTF-8\r\nX-Upload-Content-Type: video/*\r\n"
                                                 "X-Upload-Content-Length: " + std::to_string(f.size) + "\r\n", meta_json, body, 1 << 16);
        const std::string loc = psplay::g_http_location;
        if (st != 200 || loc.empty()) { fail("YouTube refused the upload (HTTP " + std::to_string(st) + "): " + api_error(body)); return; }
        FILE *fp = std::fopen(f.path.c_str(), "rb");
        if (!fp) { fail("Cannot read " + f.name); return; }
        const long long chunk = 8LL << 20;   // a multiple of 256 KB, as the API wants
        std::string buf, last;
        long long off = 0;
        while (off < f.size && !quit_)
        {
            const long long n = std::min(chunk, f.size - off);
            buf.resize(static_cast<std::size_t>(n));
            if (std::fread(&buf[0], 1, static_cast<std::size_t>(n), fp) != static_cast<std::size_t>(n)) { std::fclose(fp); fail("Read error in " + f.name); return; }
            int s2 = -1;
            for (int attempt = 0; attempt < 4 && !quit_; ++attempt)
            {
                last.clear();
                s2 = psplay::https_request_fwd(psplay::split_url(loc), "PUT", "Content-Range: bytes " + std::to_string(off) + "-" + std::to_string(off + n - 1) + "/" +
                                               std::to_string(f.size) + "\r\n", buf, last, 1 << 16);
                if (s2 == 308 || s2 == 200 || s2 == 201) break;
                std::this_thread::sleep_for(std::chrono::seconds(2 + attempt * 2));
            }
            if (s2 != 308 && s2 != 200 && s2 != 201) { std::fclose(fp); fail("The upload stopped (HTTP " + std::to_string(s2) + ")"); return; }
            off += n;
            up_done_ = off;
        }
        std::fclose(fp);
        if (quit_) return;
        std::string vid;
        if (cJSON *j = cJSON_Parse(last.c_str())) { const cJSON *id = cJSON_GetObjectItemCaseSensitive(j, "id"); if (cJSON_IsString(id)) vid = id->valuestring; cJSON_Delete(j); }
        std::string thumb_note;
        if (!vid.empty() && (mode >= 1 && mode <= 4))
        {   // the thumbnail: the frame as a JPEG, or your image (YouTube allows custom thumbnails on verified accounts)
            std::string img, type = "image/jpeg";
            if (mode == 4 && !image.empty())
            {
                if (FILE *ip = std::fopen(image.c_str(), "rb"))
                {
                    char b[65536];
                    std::size_t r;
                    while ((r = std::fread(b, 1, sizeof b, ip)) > 0 && img.size() < (3u << 20)) img.append(b, r);
                    std::fclose(ip);
                }
                if (image.size() > 4 && (image.compare(image.size() - 4, 4, ".png") == 0 || image.compare(image.size() - 4, 4, ".PNG") == 0)) type = "image/png";
            }
            else if (!rgb.empty()) img = psplay::bp::jpeg_encode(rgb.data(), tw, th, 90);
            if (!img.empty())
            {
                std::string tb;
                const int ts = psplay::https_request_fwd(psplay::split_url("https://www.googleapis.com/upload/youtube/v3/thumbnails/set?videoId=" + vid), "POST",
                                                         "Authorization: Bearer " + tok + "\r\nContent-Type: " + type + "\r\n", img, tb, 1 << 16);
                thumb_note = ts == 200 ? "  \xC2\xB7  thumbnail set" : "  \xC2\xB7  thumbnail refused: " + api_error(tb);
            }
        }
        { std::lock_guard<std::mutex> lk(cmx_); up_msg_ = std::string("Uploaded as ") + kPrivacy[priv] + ": YouTube processes it for a few minutes" + thumb_note; }
        up_state_ = 2;
    });
}

void Pyms::draw_upload(gfx::DrawList &l) const
{
    if (form_open_) { draw_form(l); return; }
    const ui::Fonts &f = context_.fonts;
    ui::text(l, f.regular, "Your videos: PS5 captures, /data/pyms/upload, USB drives", 172, 236, 19, kSub);
    l.rounded_rect({1440, 210, 400, 44}, 22, kWhite.with_alpha(0.08f));
    ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::triangle, 1470, 232, 22);
    ui::text(l, f.semibold, std::string("Privacy: ") + kPrivacy[privacy_], 1494, 239, 18, kAccL);
    if (files_.empty()) { ui::text(l, f.semibold, "No videos found", 172, 330, 26, kWhite); ui::text(l, f.regular, "Copy .mp4 or .webm files to /data/pyms/upload or to a USB drive", 172, 370, 19, kDim); }
    const int first = std::max(0, file_sel_ - 4);
    for (int k = first; k < static_cast<int>(files_.size()) && k < first + 6; ++k)
    {
        const LocalFile &lf = files_[static_cast<std::size_t>(k)];
        const float y0 = 280 + (k - first) * 84.0f;
        const bool on = k == file_sel_ && !chip_focus_;
        l.bordered_rect({162, y0, 1680, 72}, 16, kWhite.with_alpha(on ? 0.12f : 0.05f), on ? 3.0f : 0.0f, on ? kWhite : kWhite.with_alpha(0.0f));
        ui::text(l, f.semibold, cut(lf.name, 70), 190, y0 + 32, 21, kWhite);
        ui::text(l, f.regular, cut(lf.path.substr(0, lf.path.rfind('/')), 80) + "  \xC2\xB7  " + human_size(lf.size), 190, y0 + 58, 15, kSub);
    }
    if (up_state_ != 0)
    {
        std::string msg; { std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(cmx_)); msg = up_msg_; }
        l.bordered_rect({162, 800, 1680, 86}, 18, kPanel.with_alpha(0.95f), 2, up_state_ == 3 ? Color::rgb(0xfca5a5) : kAcc.with_alpha(0.6f));
        const float fr = up_total_ > 0 ? static_cast<float>(static_cast<double>(up_done_.load()) / static_cast<double>(up_total_)) : 0.0f;
        l.rounded_rect({190, 852, 1620, 8}, 4, kWhite.with_alpha(0.15f));
        if (fr > 0) l.gradient_rect_h({190, 852, std::max(8.0f, 1620 * fr), 8}, 4, kAcc, kAcc2);
        ui::text(l, f.semibold, up_state_ == 1 ? "Uploading  \xC2\xB7  " + human_size(up_done_.load()) + " of " + human_size(up_total_) : cut(msg, 110), 190, 834, 19,
                 up_state_ == 3 ? Color::rgb(0xfca5a5) : kWhite);
    }
}

void Pyms::draw_form(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    if (thumb_dirty_)
    {   // the frame, as a texture for the preview
        std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(tmx_));
        if (!thumb_rgb_.empty())
        {
            if (thumb_tex_ == 0)
            {
                glGenTextures(1, &thumb_tex_);
                glBindTexture(GL_TEXTURE_2D, thumb_tex_);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }
            glBindTexture(GL_TEXTURE_2D, thumb_tex_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, thumb_w_, thumb_h_, 0, GL_RGB, GL_UNSIGNED_BYTE, thumb_rgb_.data());
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        }
        thumb_dirty_ = false;
    }
    const LocalFile *lf = file_sel_ >= 0 && file_sel_ < static_cast<int>(files_.size()) ? &files_[static_cast<std::size_t>(file_sel_)] : nullptr;
    int vw, vh; double dur;
    { std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(tmx_)); vw = src_w_; vh = src_h_; dur = up_dur_; }
    std::string qual = "Original";   // YouTube keeps it and makes the lower qualities itself
    if (vw > 0) qual += "  \xC2\xB7  " + std::to_string(vw) + "x" + std::to_string(vh);
    if (dur > 0) qual += "  \xC2\xB7  " + clock_text(dur);
    if (lf) qual += "  \xC2\xB7  " + human_size(lf->size);
    std::string thumb = kThumb[thumb_mode_];
    if (thumb_mode_ == 4) thumb = images_.empty() ? std::string("no image in /data/pyms/upload or USB") : "Your image: " + images_[static_cast<std::size_t>(image_sel_ % static_cast<int>(images_.size()))].name;
    const std::pair<std::string, std::string> rows[] = {
        {"Title", up_title_}, {"Description", up_desc_.empty() ? std::string("(empty)") : up_desc_}, {"Tags", up_tags_.empty() ? std::string("(none)") : up_tags_},
        {"Privacy", kPrivacy[privacy_]}, {"Category", kCats[up_cat_].name}, {"Made for kids", up_kids_ ? "Yes" : "No"}, {"Thumbnail", thumb},
        {"Quality", qual}, {"Upload now", ""}};
    for (int i = 0; i < 9; ++i)
    {
        const float y = 214 + i * 72.0f;
        const bool on = i == form_sel_;
        const bool arrows = i >= 3 && i <= 6;
        if (i == 8) l.bordered_rect({172, y, 1020, 62}, 31, on ? kAcc : kAcc.with_alpha(0.35f), on ? 3.0f : 0.0f, kWhite);
        else l.bordered_rect({172, y, 1020, 62}, 16, kWhite.with_alpha(on ? 0.12f : 0.05f), on ? 3.0f : 0.0f, on ? kWhite : kWhite.with_alpha(0.0f));
        ui::text(l, f.semibold, rows[i].first, i == 8 ? 682.0f : 196.0f, y + 39, 21, i == 8 ? (on ? kAccDk : kWhite) : kWhite, i == 8 ? gfx::Align::center : gfx::Align::left);
        if (i < 8) ui::text(l, f.regular, (on && arrows ? "<  " : "") + cut(rows[i].second, 52) + (on && arrows ? "  >" : ""), 1168, y + 39, 19, arrows ? kAccL : kSub, gfx::Align::right);
    }
    l.rounded_rect({1240, 214, 600, 338}, 18, Color::rgb(0x000000, 0.5f));
    if (thumb_mode_ >= 1 && thumb_mode_ <= 3 && thumb_tex_ && thumb_state_ == 2) l.image(thumb_tex_, {1240, 214, 600, 338}, gfx::kFullUv, kWhite, 18);
    else ui::text(l, f.regular, thumb_mode_ == 0 ? "YouTube picks a frame after processing" : thumb_mode_ == 4 ? "Your image is sent after the video" :
                  thumb_state_ == 1 ? "Taking the frame..." : "No frame could be read", 1540, 390, 19, kSub, gfx::Align::center);
    ui::text(l, f.regular, "Custom thumbnails need a verified YouTube account", 1240, 580, 15, kDim);
    if (up_state_ != 0)
    {
        std::string msg; { std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(cmx_)); msg = up_msg_; }
        l.bordered_rect({1240, 620, 600, 150}, 18, kPanel.with_alpha(0.95f), 2, up_state_ == 3 ? Color::rgb(0xfca5a5) : kAcc.with_alpha(0.6f));
        const float fr = up_total_ > 0 ? static_cast<float>(static_cast<double>(up_done_.load()) / static_cast<double>(up_total_)) : 0.0f;
        ui::text(l, f.semibold, up_state_ == 1 ? "Uploading  \xC2\xB7  " + human_size(up_done_.load()) + " of " + human_size(up_total_) : cut(msg, 52), 1266, 664, 18,
                 up_state_ == 3 ? Color::rgb(0xfca5a5) : kWhite);
        if (up_state_ != 1) ui::text(l, f.regular, cut(msg.size() > 52 ? msg.substr(49) : std::string(), 56), 1266, 694, 15, kSub);
        l.rounded_rect({1266, 730, 548, 8}, 4, kWhite.with_alpha(0.15f));
        if (fr > 0) l.gradient_rect_h({1266, 730, std::max(8.0f, 548 * fr), 8}, 4, kAcc, kAcc2);
    }
}

void Pyms::draw_info(gfx::DrawList &l) const
{
    const Item *it = current();
    if (!it) return;
    const ui::Fonts &f = context_.fonts;
    const Meta m = meta(*it);
    l.bordered_rect({1180, 150, 680, 560}, 28, Color::rgb(0x120812, 0.92f), 2, kAcc.with_alpha(0.5f));
    ui::text(l, f.title.font ? f.title : f.semibold, "VIDEO INFO", 1216, 210, 36, kAccL);
    const std::pair<std::string, std::string> rows[] = {{"Title", it->title}, {"Channel", m.channel}, {"Views", m.views.empty() ? "-" : m.views},
                                                        {"Uploaded", m.when.empty() ? "-" : m.when}, {"Length", m.duration.empty() ? clock_text(player_.duration()) : m.duration}};
    for (int i = 0; i < 5; ++i)
    {
        ui::text(l, f.regular, rows[i].first, 1216, 270 + i * 86, 17, kDim);
        ui::text(l, f.semibold, cut(rows[i].second, 46), 1216, 300 + i * 86, 23, kWhite);
    }
    ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::triangle, 1230, 684, 22);
    ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::circle, 1262, 684, 22);
    ui::text(l, f.regular, "close", 1284, 690, 16, kDim);
}

// ------------------------------------------------------------------ drawing
void Pyms::cover(gfx::DrawList &l, const std::string &url, Rect r, float radius, bool hd) const
{
    const std::uint32_t t = url.empty() ? 0 : hd ? psplay::CoverCache::get().texture_hd(url) : psplay::CoverCache::get().texture(url);
    if (t) l.image(t, r, gfx::kFullUv, kWhite, radius);
    else
    {
        l.gradient_rect(r, radius, Color::rgb(0x3a1030), Color::rgb(0x1a0a1a));
        const float cx = r.x + r.w / 2, cy = r.y + r.h / 2, s = std::min(r.w, r.h) * 0.12f;
        for (int i = 0; i < 5; ++i)
        {
            static const float kH[] = {.4f, .7f, 1.f, .75f, .5f};
            l.rounded_rect({cx + (i - 2) * s * 1.5f - s * .4f, cy - kH[i] * s * 2, s * .8f, kH[i] * s * 4}, s * .4f, kAcc.with_alpha(0.55f));
        }
    }
}

void Pyms::draw_rail(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    l.rounded_rect({0, 0, 124, 1000}, 0, kWhite.with_alpha(0.035f));
    l.gradient_rect({31, 29, 62, 62}, 14, kAcc, Color::rgb(0xb0127a));
    static const float kH[] = {.28f, .52f, .78f, .58f, .36f};
    for (int i = 0; i < 5; ++i) l.rounded_rect({62 + (i - 2) * 9.3f - 2.9f, 60 - kH[i] * 28, 5.8f, kH[i] * 56}, 2.9f, kWhite);
    for (int i = 0; i < kSecCount; ++i)
    {
        const float y = 168 + i * 120;
        const bool on = i == sec_;
        if (on) l.rounded_rect({22, y - 36, 80, 62}, 20, kAcc.with_alpha(0.24f));
        vicon(l, i, 62, y - 4, 40, on ? kWhite : kSub);
        ui::text(l, on ? f.semibold : f.regular, kSecName[i], 62, y + 50, 14, on ? kWhite : kDim, gfx::Align::center);
    }
}

void Pyms::draw_list(gfx::DrawList &l, const Page &p, bool grid) const
{
    const ui::Fonts &f = context_.fonts;
    const ui::FontRef &title = f.title.font ? f.title : f.semibold;
    std::string head = p.title.empty() ? std::string(kSecName[sec_]) : p.title;
    if (sec_ == kHome && nav_[kHome].size() == 1) head = "Good evening";
    std::string up = head; for (auto &c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    ui::text(l, title, cut(up, 40), 172, 104, 66, kWhite);
    if (sec_ == kVideos)
    {   // the chips: Up from the first row of the grid reaches them
        float x = 172;
        for (int i = 0; i < kChipCount; ++i)
        {
            const float w = 44.0f + std::strlen(kChips[i]) * 10.5f;
            const bool act = i == chip_, foc = chip_focus_ && i == chip_;
            l.bordered_rect({x, 130, w, 44}, 22, act ? kAcc : kWhite.with_alpha(0.09f), foc ? 3.0f : 0.0f, foc ? kWhite : kWhite.with_alpha(0.0f));
            ui::text(l, f.semibold, kChips[i], x + w / 2, 159, 18, act ? kAccDk : kWhite, gfx::Align::center);
            x += w + 10;
        }
        if (chip_ == kChipChannel && chan_state_ == 2)
        {
            std::string t, sb, ct;
            { std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(cmx_)); t = chan_title_; sb = chan_subs_; ct = chan_count_; }
            ui::text(l, f.semibold, cut(t, 34) + "  \xC2\xB7  " + (sb.empty() ? std::string("hidden") : sb) + " subscribers  \xC2\xB7  " + ct + " videos", 1840, 92, 20, kAccL, gfx::Align::right);
        }
    }
    if (sec_ == kSearch)
    {
        static const char *kWhat[] = {"Songs", "Albums", "Playlists", "Videos"};
        float x = 172;
        for (int i = 0; i < 4; ++i)
        {
            const float w = 44.0f + std::strlen(kWhat[i]) * 11.0f;
            l.bordered_rect({x, 130, w, 44}, 22, i == skind_ ? kAcc : kWhite.with_alpha(0.09f), kind_focus_ && i == skind_ ? 3.0f : 0.0f, kind_focus_ && i == skind_ ? kWhite : kWhite.with_alpha(0.0f));
            ui::text(l, f.semibold, kWhat[i], x + w / 2, 159, 19, i == skind_ ? kAccDk : kWhite, gfx::Align::center);
            x += w + 12;
        }
        if (p.node.empty())
        {
            ui::text(l, f.regular, "Press", 172, 260, 22, kSub);
            ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::square, 252, 252, 24);
            ui::text(l, f.regular, "to type with the PS5 keyboard  \xC2\xB7  \xE2\x86\x91 chooses songs, albums, playlists or videos", 276, 260, 22, kSub);
        }
    }
    if (p.loading) { ui::text(l, f.semibold, "Loading...", 172, 300, 26, kSub); return; }
    if (!p.err.empty()) { ui::text(l, f.semibold, "Nothing to show here", 172, 300, 26, kWhite); ui::text(l, f.regular, cut(p.err, 90), 172, 340, 19, kDim); }
    if (p.items.empty() && p.loaded && p.err.empty() && !p.node.empty()) ui::text(l, f.semibold, "Nothing found", 172, 300, 26, kWhite);
    const int n = static_cast<int>(p.items.size());
    if (grid)
    {
        const int row0 = std::max(0, p.sel / 4 - 1);
        for (int k = row0 * 4; k < n && k < row0 * 4 + 8; ++k)
        {
            const Item &it = p.items[static_cast<std::size_t>(k)];
            const float x0 = 172 + (k % 4) * 424.0f, y0 = 220 + ((k / 4) - row0) * 330.0f;
            if (k == p.sel && !chip_focus_) l.bordered_rect({x0 - 10, y0 - 10, 420, 330}, 20, kWhite.with_alpha(0.08f), 3, kWhite);
            cover(l, it.image, {x0, y0, 400, 225}, 14);
            const Meta m = meta(it);
            if (!m.duration.empty())
            {   // the length on the thumbnail, or LIVE in red
                const bool live = m.duration == "LIVE";
                const float bw = 16.0f + m.duration.size() * 9.5f;
                l.rounded_rect({x0 + 390 - bw, y0 + 189, bw, 26}, 6, live ? kAcc : Color::rgb(0x000000, 0.78f));
                ui::text(l, f.semibold, m.duration, x0 + 390 - bw / 2, y0 + 208, 15, kWhite, gfx::Align::center);
            }
            ui::text(l, f.semibold, cut(it.title, 38), x0, y0 + 258, 19, kWhite);
            ui::text(l, f.regular, cut(m.channel, 44), x0, y0 + 284, 15, kSub);
            std::string vw = m.views;
            if (!m.when.empty()) vw += (vw.empty() ? "" : "  \xC2\xB7  ") + m.when;
            ui::text(l, f.regular, cut(vw, 48), x0, y0 + 306, 15, kDim);
        }
        return;
    }
    const int first = std::max(0, p.sel - 4);
    for (int k = first; k < n && k < first + 7; ++k)
    {
        const Item &it = p.items[static_cast<std::size_t>(k)];
        const float y0 = 200 + (k - first) * 96.0f;
        if (k == p.sel) l.bordered_rect({162, y0 - 8, 1560, 88}, 16, kWhite.with_alpha(0.10f), 3, kWhite);
        cover(l, it.image, {176, y0, 72, 72}, it.id.rfind("ytch:", 0) == 0 ? 36.0f : 10.0f); // channels: round, as on YouTube
        ui::text(l, f.semibold, cut(it.title, 70), 270, y0 + 32, 22, kWhite);
        ui::text(l, f.regular, cut(it.sub, 90), 270, y0 + 60, 17, kSub);
        if (it.folder && !is_video_item(it)) { const float xy[] = {1672, y0 + 24, 1690, y0 + 36, 1672, y0 + 48}; l.polygon(xy, 3, kDim); }
    }
}

void Pyms::upload_frame() const
{
    int w = 0, h = 0;
    if (!player_.active() || !player_.grab_video(rgba_, w, h) || w <= 0 || h <= 0) return;
    if (vtex_ == 0)
    {
        glGenTextures(1, &vtex_);
        glBindTexture(GL_TEXTURE_2D, vtex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, vtex_);
    if (w != vw_ || h != vh_) { glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba_.data()); vw_ = w; vh_ = h; }
    else glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba_.data());
}

void Pyms::draw_playing(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const Item *it = current();
    if (!it) { ui::text(l, f.semibold, "Nothing is playing", 172, 300, 30, kWhite); ui::text(l, f.regular, "Pick a song in Home, Library or Search", 172, 344, 20, kSub); return; }
    cover(l, it->image, {180, 112, 470, 470}, 24, true);
    const ui::FontRef &title = f.title.font ? f.title : f.semibold;
    std::string up = cut(it->title, 22); for (auto &c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    ui::text(l, title, up, 180, 660, 64, kWhite);
    ui::text(l, f.regular, cut(it->sub, 48), 180, 698, 21, kSub);
    const double pos = player_.position(), dur = player_.duration();
    l.rounded_rect({180, 734, 470, 6}, 3, kWhite.with_alpha(0.2f));
    if (dur > 0) l.gradient_rect_h({180, 734, std::max(6.0f, 470.0f * static_cast<float>(std::clamp(pos / dur, 0.0, 1.0))), 6}, 3, kAcc, kAcc2);
    ui::text(l, f.regular, clock_text(pos), 180, 768, 16, kDim);
    ui::text(l, f.regular, clock_text(dur), 650, 768, 16, kDim, gfx::Align::right);
    l.circle(415, 846, 42, kWhite);
    vicon(l, player_.paused() ? 1 : 6, 415, 846, 40, kAccDk);
    vicon(l, 7, 315, 846, 40, kWhite);
    vicon(l, 8, 515, 846, 40, kWhite);
    if (opening_ == 1) ui::text(l, f.regular, "Opening...", 415, 920, 17, kSub, gfx::Align::center);
    l.bordered_rect({720, 100, 1140, 860}, 32, Color::rgb(0x000000, 0.3f), 1, kWhite.with_alpha(0.1f));
    static const char *kTabs[] = {"Up next", "Video"};
    for (int i = 0; i < 2; ++i)
    {
        const float x = 780 + i * 180;
        ui::text(l, f.semibold, kTabs[i], x, 160, 23, i == ptab_ ? kWhite : kDim);
        if (i == ptab_) l.rounded_rect({x, 178, i ? 64.0f : 90.0f, 5}, 2.5f, kAcc);
    }
    if (ptab_ == 1)
    {
        if (cur_video_ && vtex_) l.image(vtex_, {780, 230, 1020, 574}, gfx::kFullUv, kWhite, 16);
        else ui::text(l, f.regular, cur_video_ ? "Starting the video..." : "This is a song: videos play here and in Videos", 780, 300, 20, kSub);
        if (cur_video_) { ui::draw_button(l, f, ui::GlyphStyle::dark(), ui::Button::triangle, 792, 844, 22); ui::text(l, f.regular, "full screen", 814, 850, 18, kDim); }
        return;
    }
    const int first = std::max(0, qpos_ - 1);
    for (int k = first; k < static_cast<int>(queue_.size()) && k < first + 7; ++k)
    {
        const Item &q = queue_[static_cast<std::size_t>(k)];
        const float y0 = 220 + (k - first) * 92.0f;
        if (k == qpos_) l.rounded_rect({764, y0 - 8, 1060, 84}, 14, kAcc.with_alpha(0.16f));
        cover(l, q.image, {780, y0, 68, 68}, 10);
        ui::text(l, f.semibold, cut(q.title, 60), 868, y0 + 30, 21, k == qpos_ ? kAccL : kWhite);
        ui::text(l, f.regular, cut(q.sub, 70), 868, y0 + 58, 16, kSub);
    }
}

void Pyms::draw_settings(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    const ui::FontRef &title = f.title.font ? f.title : f.semibold;
    ui::text(l, title, "SETTINGS", 172, 104, 66, kWhite);
    const bool ytm = !psplay::ms::ytm_bearer().empty(), yt = !psplay::ms::yt_bearer().empty();
    const std::pair<std::string, std::string> rows[] = {
        {"YouTube Music account", ytm ? "Signed in  \xC2\xB7  choose it to change account" : "Not signed in  \xC2\xB7  choose it to sign in"},
        {"YouTube account", yt ? "Signed in  \xC2\xB7  choose it to change account" : "Not signed in  \xC2\xB7  choose it to sign in"},
        {"Sign out of both", "Removes the two accounts from this PS5"},
        {"Mini player", pip_style_ ? "A window over the content (R3 moves it)" : "A bar at the bottom"}};
    for (int i = 0; i < 4; ++i)
    {
        const float y = 200 + i * 104;
        const bool on = i == set_sel_;
        l.bordered_rect({172, y, 1100, 88}, 20, kWhite.with_alpha(on ? 0.12f : 0.05f), on ? 3.0f : 0.0f, on ? kWhite : kWhite.with_alpha(0.0f));
        ui::text(l, f.semibold, rows[i].first, 204, y + 40, 24, kWhite);
        ui::text(l, f.regular, rows[i].second, 204, y + 70, 17, kSub);
    }
    ui::text(l, f.regular, "PYMS keeps its accounts and settings in /data/pyms: it never uses PS Play's.", 172, 660, 18, kDim);
}

void Pyms::draw_bar(gfx::DrawList &l) const
{
    const Item *it = current();
    if (!it || (cur_video_ && pip_style_ == 1) || sec_ == kPlaying) return; // Playing has its own controls
    const ui::Fonts &f = context_.fonts;
    const float y0 = cur_video_ ? 872.0f : 900.0f, h = cur_video_ ? 116.0f : 86.0f;
    l.bordered_rect({144, y0, 1752, h}, 24, kPanel.with_alpha(0.95f), cur_video_ ? 2.0f : 1.0f, cur_video_ ? kAcc.with_alpha(0.6f) : kWhite.with_alpha(0.12f));
    const double pos = player_.position(), dur = player_.duration();
    if (dur > 0) l.rounded_rect({144, y0, 1752.0f * static_cast<float>(std::clamp(pos / dur, 0.0, 1.0)), 4}, 2, kAcc);
    float tx = 238;
    if (cur_video_)
    {   // the picture-in-picture bar: the video keeps playing in it
        if (vtex_) l.image(vtex_, {158, y0 + 10, 172, 97}, gfx::kFullUv, kWhite, 12); else l.rounded_rect({158, y0 + 10, 172, 97}, 12, Color::rgb(0x000000));
        l.rounded_rect({166, y0 + 18, 64, 24}, 6, Color::rgb(0x000000, 0.65f));
        ui::text(l, f.semibold, "VIDEO", 198, y0 + 36, 13, kWhite, gfx::Align::center);
        tx = 350;
    }
    else cover(l, it->image, {160, y0 + 12, 62, 62}, 10);
    ui::text(l, f.semibold, cut(it->title, 46), tx, y0 + h / 2 - 4, 21, kWhite);
    ui::text(l, f.regular, cut(it->sub, 56) + (cur_video_ ? "  \xC2\xB7  keeps playing while you browse" : ""), tx, y0 + h / 2 + 22, 16, kSub);
    vicon(l, 7, 900, y0 + h / 2, 30, kWhite);
    l.circle(1000, y0 + h / 2, 32, kWhite);
    vicon(l, player_.paused() ? 1 : 6, 1000, y0 + h / 2, 30, kAccDk);
    vicon(l, 8, 1100, y0 + h / 2, 30, kWhite);
    ui::text(l, f.regular, clock_text(pos) + " / " + clock_text(dur), 1160, y0 + h / 2 + 7, 17, kSub);
    if (cur_video_) ui::text(l, f.semibold, "Touchpad: full screen", 1860, y0 + h / 2 + 7, 17, kWhite, gfx::Align::right);
}

void Pyms::draw_pip(gfx::DrawList &l) const
{
    if (!cur_video_ || full_video_ || pip_style_ != 1) return;
    const ui::Fonts &f = context_.fonts;
    const float w = 480, h = 270;
    const float x0 = (pip_corner_ % 2) ? 1404.0f : 170.0f, y0 = (pip_corner_ / 2) ? 690.0f : 40.0f;
    l.shadow({x0, y0, w, h}, 18, 30, Color::rgb(0x000000, 0.6f));
    l.bordered_rect({x0 - 3, y0 - 3, w + 6, h + 6}, 21, Color::rgb(0x000000), 3, kAcc.with_alpha(0.7f));
    if (vtex_) l.image(vtex_, {x0, y0, w, h}, gfx::kFullUv, kWhite, 18);
    const Item *it = current();
    l.gradient_rect({x0, y0 + h - 90, w, 90}, 18, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.75f));
    if (it) ui::text(l, f.semibold, cut(it->title, 40), x0 + 18, y0 + h - 36, 18, kWhite);
    ui::text(l, f.regular, clock_text(player_.position()) + " / " + clock_text(player_.duration()), x0 + 18, y0 + h - 14, 14, kSub);
    l.rounded_rect({x0 + w - 186, y0 + 12, 174, 28}, 14, Color::rgb(0x000000, 0.65f));
    ui::text(l, f.semibold, "Touchpad: full screen", x0 + w - 99, y0 + 31, 13, kWhite, gfx::Align::center);
}

void Pyms::draw_video_full(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000));
    if (vtex_ && vw_ > 0 && vh_ > 0)
    {   // letterboxed: the whole frame, centred
        const float ar = static_cast<float>(vw_) / static_cast<float>(vh_);
        float w = 1920, h = 1920 / ar;
        if (h > 1080) { h = 1080; w = 1080 * ar; }
        l.image(vtex_, {(1920 - w) / 2, (1080 - h) / 2, w, h}, gfx::kFullUv, kWhite, 0);
    }
    else ui::text(l, f.semibold, opening_ == 1 ? "Opening the video..." : "Waiting for the first frame...", 960, 540, 28, kWhite, gfx::Align::center);
    const Item *it = current();
    l.gradient_rect({0, 0, 1920, 200}, 0, Color::rgb(0x000000, 0.75f), Color::rgb(0x000000, 0.0f));
    l.gradient_rect({0, 760, 1920, 320}, 0, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.85f));
    if (it) { ui::text(l, f.semibold, cut(it->title, 80), 80, 78, 30, kWhite); ui::text(l, f.regular, cut(it->sub, 90), 80, 112, 19, kSub); }
    const double pos = player_.position(), dur = player_.duration();
    l.rounded_rect({80, 884, 1760, 6}, 3, kWhite.with_alpha(0.25f));
    if (dur > 0)
    {
        const float x = 80 + 1760.0f * static_cast<float>(std::clamp(pos / dur, 0.0, 1.0));
        l.rounded_rect({80, 884, x - 80, 6}, 3, kAcc);
        l.circle(x, 887, 10, kWhite);
    }
    ui::text(l, f.semibold, clock_text(pos) + "  /  " + clock_text(dur), 80, 930, 19, kWhite);
    char sp[24]; std::snprintf(sp, sizeof sp, "%.2gx", player_.speed());
    ui::text(l, f.semibold, std::string(sp) + "  \xC2\xB7  up to " + std::to_string(psplay::ms::yt_max_height()) + "p", 1840, 930, 18, kSub, gfx::Align::right);
}

void Pyms::draw_options(gfx::DrawList &l) const
{
    const ui::Fonts &f = context_.fonts;
    l.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.55f));
    const float x0 = 1240;
    l.bordered_rect({x0, 80, 600, 620}, 30, Color::rgb(0x1a0a18, 0.97f), 2, kAcc.with_alpha(0.6f));
    ui::text(l, f.title.font ? f.title : f.semibold, "OPTIONS", x0 + 36, 146, 40, kAccL);
    char sp[24]; std::snprintf(sp, sizeof sp, "%.2gx", player_.speed());
    const std::pair<std::string, std::string> rows[] = {{"Speed", sp}, {"Video quality", "up to " + std::to_string(psplay::ms::yt_max_height()) + "p"},
                                                        {"Mini player", pip_style_ ? "window" : "bar"}, {"Close the video", ""}, {"Back", ""}};
    for (int i = 0; i < 5; ++i)
    {
        const float y = 186 + i * 96;
        const bool on = i == opt_sel_;
        l.bordered_rect({x0 + 24, y, 552, 80}, 16, kWhite.with_alpha(on ? 0.12f : 0.05f), on ? 3.0f : 0.0f, on ? kWhite : kWhite.with_alpha(0.0f));
        ui::text(l, f.semibold, rows[i].first, x0 + 50, y + 48, 22, kWhite);
        if (!rows[i].second.empty()) ui::text(l, f.semibold, (on && i < 3 ? "<  " : "") + rows[i].second + (on && i < 3 ? "  >" : ""), x0 + 552, y + 48, 19, kAcc, gfx::Align::right);
    }
}

void Pyms::draw_hints(gfx::DrawList &l, const std::vector<std::pair<const char *, const char *>> &h) const
{
    const ui::Fonts &f = context_.fonts;
    l.rounded_rect({0, 1000, 1920, 80}, 0, Color::rgb(0x000000, 0.35f));
    float x = 80;
    for (const auto &p : h)
    {
        const std::string k = p.first;
        ui::Button b = ui::Button::cross; bool glyph = true;
        if (k == "x") b = ui::Button::cross; else if (k == "o") b = ui::Button::circle; else if (k == "sq") b = ui::Button::square; else if (k == "tri") b = ui::Button::triangle; else glyph = false;
        if (glyph) { ui::draw_button(l, f, ui::GlyphStyle::dark(), b, x + 15, 1040, 24); x += 38; }
        else { const float w = 18.0f + k.size() * 10.0f; l.rounded_rect({x, 1025, w, 30}, 8, kWhite.with_alpha(0.16f)); ui::text(l, f.semibold, k, x + w / 2, 1046, 15, kWhite, gfx::Align::center); x += w + 10; }
        x += ui::text(l, f.regular, p.second, x, 1048, 20, kSub) + 40;
    }
}

void Pyms::draw(app::Frame &frame) const
{
    gfx::DrawList &l = frame.scene;
    upload_frame();
    if (cur_video_ && full_video_)
    {
        draw_video_full(l);
        if (info_open_) draw_info(l);
        if (sugg_open_) { draw_suggestions(l); draw_hints(l, {{"\xE2\x86\x90 \xE2\x86\x92", "Choose"}, {"x", "Play"}, {"\xE2\x86\x91 / o", "Hide"}}); }
        else draw_hints(l, {{"x", "Pause"}, {"\xE2\x86\x90 \xE2\x86\x92", "10 seconds"}, {"\xE2\x86\x93", "Suggested"}, {"tri", "Info"}, {"OPTIONS", "Quality, speed"}, {"o", "Minimize"}});
        if (opt_open_) draw_options(l);
        return;
    }
    l.gradient_rect({0, 0, 1920, 1080}, 0, kBg0, kBg1);
    l.circle(1650, 120, 520, kAcc.with_alpha(0.06f));
    draw_rail(l);
    if (sec_ == kPlaying) draw_playing(l);
    else if (sec_ == kSettings) draw_settings(l);
    else
    {
        std::lock_guard<std::mutex> lk(const_cast<std::mutex &>(mx_));
        if (!nav_[sec_].empty()) draw_list(l, nav_[sec_].back(), (sec_ == kVideos && nav_[sec_].back().node != "ytsubs:") || (sec_ == kSearch && skind_ == 3));
    }
    if (sec_ == kVideos && chip_ == kChipUpload) draw_upload(l);
    draw_bar(l);
    draw_pip(l);
    if (sec_ == kPlaying) draw_hints(l, {{"x", "Play / pause"}, {"L2 / R2", "Previous / next"}, {"L1 / R1", "Tabs"}, {"\xE2\x86\x90 \xE2\x86\x92", "10 seconds"}, {"OPTIONS", "Options"}});
    else if (sec_ == kSettings) draw_hints(l, {{"x", "Choose"}, {"L1 / R1", "Sections"}, {"sq", "Search"}});
    else if (sec_ == kVideos && chip_focus_) draw_hints(l, {{"\xE2\x86\x90 \xE2\x86\x92", "Tabs"}, {"x", "Open"}, {"o", "Back to the videos"}, {"L1 / R1", "Sections"}});
    else if (sec_ == kVideos && chip_ == kChipUpload && form_open_) draw_hints(l, {{"\xE2\x86\x91 \xE2\x86\x93", "Choose"}, {"\xE2\x86\x90 \xE2\x86\x92", "Change"}, {"x", "Edit / upload"}, {"o", "Back to the files"}});
    else if (sec_ == kVideos && chip_ == kChipUpload) draw_hints(l, {{"x", "Choose this video"}, {"tri", "Privacy"}, {"\xE2\x86\x91", "Tabs"}, {"L1 / R1", "Sections"}});
    else if (sec_ == kVideos) draw_hints(l, {{"x", "Watch"}, {"\xE2\x86\x91", "Tabs"}, {"sq", "Search"}, {"OPTIONS", "Options"}, {"L1 / R1", "Sections"}, {"o", "Back"}});
    else draw_hints(l, {{"x", "Play / open"}, {"tri", "Like"}, {"sq", "Search"}, {"OPTIONS", "Options"}, {"L1 / R1", "Sections"}, {"o", "Back"}});
    if (opt_open_) draw_options(l);
    const ui::Fonts &f = context_.fonts;
    if (kbd_open_)
    {
        gfx::DrawList &ov = frame.overlay;
        ov.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.5f));
        static const char *kWhat[] = {"Songs", "Albums", "Playlists", "Videos"};
        ov.bordered_rect({300, 150, 1320, 90}, 45, Color::rgb(0x1a0a18, 0.98f), 3, kWhite);
        ui::text(ov, f.semibold, query_.empty() ? std::string("Search ") + kWhat[skind_] + "  (L1/R1 to change)" : query_ + "|", 350, 208, 32, query_.empty() ? kDim : kWhite);
        ui::Canvas c{ov, f, frame.glass_texture, clock_};
        kbd_.draw(c);
    }
    if (login_state_ == 1 || login_state_ == 2)
    {
        gfx::DrawList &ov = frame.overlay;
        ov.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x08040a, 0.94f));
        ui::text(ov, f.title.font ? f.title : f.semibold, login_music_ ? "SIGN IN TO YOUTUBE MUSIC" : "SIGN IN TO YOUTUBE", 960, 300, 56, kWhite, gfx::Align::center);
        if (login_state_ == 1) ui::text(ov, f.regular, "Asking Google for a code...", 960, 420, 24, kSub, gfx::Align::center);
        else
        {
            const std::string url = login_url_.empty() ? std::string("https://www.youtube.com/activate") : login_url_;
            ui::text(ov, f.regular, "On your phone or PC open", 700, 400, 24, kSub, gfx::Align::center);
            std::string shown = url; for (const char *pre : {"https://", "http://", "www."}) if (shown.rfind(pre, 0) == 0) shown = shown.substr(std::strlen(pre));
            ui::text(ov, f.semibold, shown, 700, 456, 36, kWhite, gfx::Align::center);
            ui::text(ov, f.regular, "and type this code", 700, 530, 24, kSub, gfx::Align::center);
            ov.rounded_rect({400, 570, 600, 120}, 24, kAcc);
            ui::text(ov, f.title.font ? f.title : f.semibold, login_code_, 700, 652, 72, kWhite, gfx::Align::center);
            // or scan: the QR opens the page with the code already in it
            const std::string qr_text = url + (url.find('?') == std::string::npos ? "?" : "&") + "user_code=" + login_code_;
            std::vector<std::uint8_t> mods;
            const int n = psplay::qr_encode(qr_text.c_str(), mods);
            ov.rounded_rect({1140, 360, 360, 360}, 22, Color::rgb(0xffffff));
            if (n > 0)
            {
                const float cell = 312.0f / static_cast<float>(n);
                for (int r = 0; r < n; ++r)
                    for (int c = 0; c < n; ++c)
                        if (mods[static_cast<std::size_t>(r * n + c)]) ov.rounded_rect({1164 + c * cell, 384 + r * cell, cell + 0.4f, cell + 0.4f}, cell * 0.2f, Color::rgb(0x2a0612));
            }
            ui::text(ov, f.semibold, "Or scan it with your phone", 1320, 760, 20, kWhite, gfx::Align::center);
        }
        ui::draw_button(ov, f, ui::GlyphStyle::dark(), ui::Button::circle, 922, 794, 24);
        ui::text(ov, f.regular, "Cancel", 946, 801, 20, kDim);
    }
    if (note_t_ > 0)
    {
        gfx::DrawList &ov = frame.overlay;
        ov.rounded_rect({560, 930, 800, 56}, 28, kAcc);
        ui::text(ov, f.semibold, note_, 960, 966, 20, kWhite, gfx::Align::center);
    }
}
} // namespace

std::unique_ptr<app::Concept> make_pyms(app::Context &context) { return std::make_unique<Pyms>(context); }
} // namespace hui::concepts
