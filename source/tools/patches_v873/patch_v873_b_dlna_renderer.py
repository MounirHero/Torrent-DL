# v8.73 (b): DLNA renewed - PS Play is a real cast target again (and a complete one).
#  Found: since v7.15 port 2124 is served by pp_webui.c, which did not answer /dlna/device.xml - the address the SSDP reply
#  advertised. Phones/PCs saw the PS5, asked for the description, got 404 and dropped it: casting to PS Play never worked.
#  - src/psplay/dmr.hpp (new, self-contained, tested on a PC): MediaRenderer with AVTransport, RenderingControl and
#    ConnectionManager (full descriptions), SOAP actions (load, play, pause, stop, seek, transport/position/media info,
#    settings, capabilities, actions, volume, mute, protocol info with the formats played), SUBSCRIBE replies, and SSDP that
#    answers every search for it and announces itself every 30 s.
#  - pp_webui.c hands /dlna/... (GET, HEAD, POST) and SUBSCRIBE / UNSUBSCRIBE to it; the /dlna web page is unchanged.
#  - The app runs the commands (load opens the player with the title; play, pause, stop, seek, volume, mute) and reports
#    state, position and length every frame. Photos cast to the PS5 are not shown yet (a note says so).
#  - DLNA page: "Visible to phones and PCs as PS5 (PS Play)" and the last command received.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copyfile(os.path.join(HERE, 'files', 'dmr.hpp'), os.path.join(ROOT, 'src/psplay/dmr.hpp'))
w = load('src/psplay/webpanel.cpp')
w = rep(w, '#include "psplay/webpanel.hpp"', '#include "psplay/webpanel.hpp"\n#include "psplay/dmr.hpp" // v8.73: DLNA renderer')
a = w.index('void WebPanel::ssdp_responder()\n{')
b = w.index('\nvoid WebPanel::serve()', a)
w = w[:a] + '''void WebPanel::ssdp_responder()
{
    // v8.73: the complete renderer's SSDP (answers every search for us, announces itself every 30 s)
    static std::atomic<bool> run{true};
    psplay::dmr::ssdp_loop(run, []() -> std::string {
        std::lock_guard<std::mutex> lk(g_ssdp_ip_mx);
        return g_ssdp_ip;
    });
}
''' + w[b:]
w += '''
// v8.73: pp_webui.c hands /dlna/... and SUBSCRIBE / UNSUBSCRIBE here; returns 1 when answered
extern "C" int pp_dmr_http(int fd, const char *hdr, const char *body, size_t blen)
{
    std::string ip;
    {
        std::lock_guard<std::mutex> lk(psplay::g_ssdp_ip_mx);
        ip = psplay::g_ssdp_ip;
    }
    return psplay::dmr::http(fd, hdr, body, blen, ip.empty() ? std::string("0.0.0.0") : ip);
}
'''
save('src/psplay/webpanel.cpp', w)
c = load('src/ppcore/pp_webui.c')
c = rep(c, '''    if (strncmp(req, "GET ", 4) == 0) {
        sp = req + 4;''', '''    /* v8.73: DLNA renderer - descriptions, SOAP control and event subscriptions (psplay/dmr.hpp) */
    if (strncmp(req, "GET /dlna/", 10) == 0 || strncmp(req, "HEAD /dlna/", 11) == 0 || strncmp(req, "POST /dlna/", 11) == 0 ||
        strncmp(req, "SUBSCRIBE ", 10) == 0 || strncmp(req, "UNSUBSCRIBE ", 12) == 0) {
        extern int pp_dmr_http(int fd, const char *hdr, const char *body, size_t blen);
        size_t blen = (g_body_start && n > (ssize_t)(g_body_start - req)) ? (size_t)(n - (g_body_start - req)) : 0;
        if (pp_dmr_http(fd, req, g_body_start, blen)) { free(req); goto cleanup; }
    }
    if (strncmp(req, "GET ", 4) == 0) {
        sp = req + 4;''')
save('src/ppcore/pp_webui.c', c)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''#include "psplay/voice.hpp"          // v8.72: voice commands''', '''#include "psplay/voice.hpp"          // v8.72: voice commands
#include "psplay/dmr.hpp"            // v8.73: DLNA renderer (cast to the PS5)''')
s = rep(s, '''            voice_update(input, feedback); // v8.72: hold L3 to speak''', '''            voice_update(input, feedback); // v8.72: hold L3 to speak
            dmr_tick(feedback);            // v8.73: what phones and PCs cast to the PS5''')
s = rep(s, '''        page_header(list, "Media", "DLNA");''', '''        page_header(list, "Media", "DLNA");
        { // v8.73: PS Play is a cast target
            const std::string last = psplay::dmr::last_controller();
            ui::text(list, context_.fonts.semibold, T("Cast to this PS5: visible as \\"PS5 (PS Play)\\"", "Trasmetti a questa PS5: visibile come \\"PS5 (PS Play)\\""),
                     1824, 222, 20, Color::rgb(0x58d68d), gfx::Align::right);
            if (!last.empty())
                ui::text(list, context_.fonts.regular, (std::string(T("Last command received: ", "Ultimo comando ricevuto: ")) + last).c_str(), 1824, 248, 17,
                         kWhite.with_alpha(0.5f), gfx::Align::right);
        }''')
impl = r'''    // ================= v8.73: DLNA renderer - what phones and PCs cast to the PS5 =================
    std::string dmr_uri_;
    int dmr_vol_ = 100;
    bool dmr_mute_ = false;
    void dmr_tick(app::Feedback &feedback)
    {
        std::string c;
        while (psplay::dmr::pop_cmd(c))
        {
            const bool ours = !dmr_uri_.empty() && media_path_ == dmr_uri_;
            if (c.rfind("load|", 0) == 0)
            {
                const std::string rest = c.substr(5);
                const std::size_t sep = rest.rfind('|');
                const std::string url = rest.substr(0, sep), title = sep == std::string::npos ? std::string() : rest.substr(sep + 1);
                std::string low = url;
                for (char &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (low.find(".jpg") != std::string::npos || low.find(".jpeg") != std::string::npos || low.find(".png") != std::string::npos)
                {
                    store_note_ = T("A photo was cast to the PS5: photos are not shown yet", "Una foto e' stata trasmessa alla PS5: le foto non sono ancora mostrate");
                    continue;
                }
                if (context_.mixer && video_.open(url))
                {
                    if (!context_.mixer->swap_stream(1, &video_.ring_)) context_.mixer->attach_stream(1, &video_.ring_);
                    context_.mixer->set_stream_gain(1, dmr_mute_ ? 0.0f : dmr_vol_ / 100.0f, 0.05f);
                    media_path_ = url;
                    media_name_ = !title.empty() ? title : url.substr(url.find_last_of('/') + 1);
                    play_time_ = 0.0f;
                    playing_ = true;
                    resume_checked_ = true;
                    page_accent_ = accent_or(Color::rgb(0x4b8fe8));
                    apply_palette(false);
                    page_ = Page::video;
                    dmr_uri_ = url;
                    store_note_ = std::string(T("Cast to the PS5: ", "Trasmesso alla PS5: ")) + media_name_;
                    PPL_I("dlna", "renderer plays %s (%s)", psplay::redact_url(url).c_str(), media_name_.c_str());
                    feedback.play(audio::Cue::open, 0.9f);
                }
                else
                {
                    store_note_ = std::string(T("Could not open what was cast: ", "Impossibile aprire quanto trasmesso: ")) + psplay::redact_url(url);
                    PPL_W("dlna", "renderer could not open %s", psplay::redact_url(url).c_str());
                }
            }
            else if (c == "play" && ours) video_.set_paused(false);
            else if (c == "pause" && ours) video_.set_paused(true);
            else if (c == "stop")
            {
                if (ours && page_ == Page::video) { video_.close(); playing_ = false; close_page(feedback); }
                dmr_uri_.clear();
            }
            else if (c.rfind("seek|", 0) == 0 && ours) video_.seek_to(std::max(0.0, std::atof(c.c_str() + 5)));
            else if (c.rfind("vol|", 0) == 0) { dmr_vol_ = std::clamp(std::atoi(c.c_str() + 4), 0, 100); if (context_.mixer && ours) context_.mixer->set_stream_gain(1, dmr_mute_ ? 0.0f : dmr_vol_ / 100.0f, 0.05f); }
            else if (c.rfind("mute|", 0) == 0) { dmr_mute_ = c[5] == '1'; if (context_.mixer && ours) context_.mixer->set_stream_gain(1, dmr_mute_ ? 0.0f : dmr_vol_ / 100.0f, 0.05f); }
        }
        int ts = 0;
        if (!dmr_uri_.empty() && media_path_ == dmr_uri_ && page_ == Page::video && playing_) ts = video_.paused() ? 2 : 1;
        else if (!dmr_uri_.empty() && page_ != Page::video) dmr_uri_.clear(); // the user left the player
        psplay::dmr::set_state(ts, ts ? video_.position() : 0.0, ts ? video_.duration() : 0.0, dmr_vol_, dmr_mute_);
    }
'''
s = rep(s, '    // ================= v8.72: voice commands =================', impl + '    // ================= v8.72: voice commands =================')
save('src/concepts/psplay.cpp', s)
print('patch_v873_b_dlna_renderer: ok')
