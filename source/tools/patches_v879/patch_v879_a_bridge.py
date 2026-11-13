# v8.79 (a): web panel phase 2 - the bridge between the panel and the app.
#  - ppw (ppcore_webui_glue): JSON snapshots by key (the app publishes them, the server returns them; the server remembers
#    when the panel last asked, so the app works only while the panel is open) and a queue of commands from the panel.
#  - Server: GET /api/v2/get?k=settings|games|music, POST /api/v2/cmd (c=...).
#  - App (web_tick): launch|ID starts a game, music|N plays a song, musicscan, set|ID|+1/-1 and act|ID change a setting by
#    running the console's own Left/Right or Cross on that row (same saving and side effects as on the PS5). The settings
#    snapshot is made by the settings drawing code (labels and values exactly as on the console), with the screen reader
#    muted; rows are marked as actions (min >= max in the settings table) or values.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
# ---- glue
h = load('src/ppcore/ppcore_webui_glue.hpp')
i = h.rindex('}')  # end of namespace ppw (last closing brace)
h = h[:i] + '''// v8.79: web panel bridge - JSON snapshots by key and commands from the panel
void publish_json(const std::string &key, std::string json);
bool wanted(const char *key); // the panel asked for this key in the last 6 s
bool take_cmd(std::string &out);
''' + h[i:]
save('src/ppcore/ppcore_webui_glue.hpp', h)
g = load('src/ppcore/ppcore_webui_glue.cpp')
g += r'''
// ================= v8.79: web panel bridge =================
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
namespace
{
std::mutex g_wb_mx;
std::map<std::string, std::string> g_wb_json;
std::map<std::string, std::chrono::steady_clock::time_point> g_wb_asked;
std::deque<std::string> g_wb_cmds;
} // namespace
namespace ppw
{
void publish_json(const std::string &key, std::string json)
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    g_wb_json[key] = std::move(json);
}
bool wanted(const char *key)
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    auto it = g_wb_asked.find(key);
    return it != g_wb_asked.end() && std::chrono::steady_clock::now() - it->second < std::chrono::seconds(6);
}
bool take_cmd(std::string &out)
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    if (g_wb_cmds.empty()) return false;
    out = std::move(g_wb_cmds.front());
    g_wb_cmds.pop_front();
    return true;
}
} // namespace ppw
extern "C" char *pp_wb_get(const char *key) // malloc'd copy for the server, or NULL while the app has not published yet
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    g_wb_asked[key] = std::chrono::steady_clock::now();
    auto it = g_wb_json.find(key);
    if (it == g_wb_json.end()) return nullptr;
    char *p = static_cast<char *>(std::malloc(it->second.size() + 1));
    if (p) std::memcpy(p, it->second.c_str(), it->second.size() + 1);
    return p;
}
extern "C" void pp_wb_cmd(const char *cmd)
{
    std::lock_guard<std::mutex> lk(g_wb_mx);
    if (g_wb_cmds.size() < 64) g_wb_cmds.emplace_back(cmd);
}
'''
save('src/ppcore/ppcore_webui_glue.cpp', g)
# ---- server routes
c = load('src/ppcore/pp_webui.c')
c = rep(c, '''    if (strcmp(path, "/v2/app.css") == 0) {''', '''    if (strcmp(path, "/api/v2/get") == 0) { /* v8.79: snapshots published by the app (settings, games, music) */
        extern char *pp_wb_get(const char *key);
        char k[32] = {0};
        if (query) query_param(query, "k", k, sizeof(k));
        char *j = k[0] ? pp_wb_get(k) : NULL;
        reply(fd, "200 OK", "application/json", j ? j : "{\\"pending\\":true}");
        free(j);
        goto cleanup;
    }
    if (strcmp(path, "/api/v2/cmd") == 0 && is_post && body) { /* v8.79: a command for the app */
        extern void pp_wb_cmd(const char *cmd);
        char cm[700] = {0};
        query_param(body, "c", cm, sizeof(cm));
        if (cm[0]) pp_wb_cmd(cm);
        reply(fd, "200 OK", "application/json", cm[0] ? "{\\"ok\\":true}" : "{\\"ok\\":false}");
        goto cleanup;
    }
    if (strcmp(path, "/v2/app.css") == 0) {''')
save('src/ppcore/pp_webui.c', c)
# ---- app
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            {T("Voice commands (hold L3)", "Comandi vocali (tieni L3)"), &tool_row_, 0, 0, kJbNames},          // v8.72
        };''', '''            {T("Voice commands (hold L3)", "Comandi vocali (tieni L3)"), &tool_row_, 0, 0, kJbNames},          // v8.72
        };
        for (std::size_t wi = 0; wi < sizeof(rows) / sizeof(rows[0]) && wi < web_row_tool_.size(); ++wi) // v8.79: actions vs values
            web_row_tool_[wi] = rows[wi].max <= rows[wi].min;
        web_rows_known_ = true;''')
s = rep(s, '''    void sr_say(int place, const std::string &text) const
    {''', '''    void sr_say(int place, const std::string &text) const
    {
        if (sr_mute_) return; // v8.79: the web panel's settings snapshot must not be read aloud''')
s = rep(s, '''                                                   "AUDIO", T("CUSTOMIZATION", "PERSONALIZZAZIONE"), T("SYSTEM", "SISTEMA")}; // v8.65 order''', '''                                                   "AUDIO", T("CUSTOMIZATION", "PERSONALIZZAZIONE"), T("SYSTEM", "SISTEMA")}; // v8.65 order
        if (ppw::wanted("settings") && clock_ - web_set_pub_t_ >= 0.5) // v8.79: the web panel's settings, exactly as shown here
        {
            web_set_pub_t_ = clock_;
            auto jesc = [](const std::string &x) {
                std::string o;
                for (const char ch : x) { if (ch == '"' || ch == '\\\\') { o += '\\\\'; o += ch; } else if (static_cast<unsigned char>(ch) >= 0x20) o += ch; }
                return o;
            };
            auto row_json = [&](int id) {
                const Row &r = rows[id];
                const std::string v = r.value;
                const char *k = r.toggle >= 0 ? "toggle" : (web_rows_known_ && web_row_tool_[static_cast<std::size_t>(id)]) ? "action" : "value";
                return std::string("{\\"id\\":") + std::to_string(id) + ",\\"l\\":\\"" + jesc(r.label ? r.label : "") + "\\",\\"v\\":\\"" + jesc(v) + "\\",\\"k\\":\\"" + k +
                       "\\",\\"t\\":" + ((web_rows_known_ && web_row_tool_[static_cast<std::size_t>(id)]) ? "1" : "0") + "}";
            };
            const int keep_sub = set_sub_;
            set_sub_ = -1;
            std::string j = "{\\"sections\\":[";
            for (int gi = 0; gi < kSetGroups; ++gi)
            {
                if (gi) j += ",";
                j += std::string("{\\"n\\":\\"") + jesc(kSecNames[gi]) + "\\",\\"rows\\":[";
                const int *grp = set_group(gi);
                bool first = true;
                for (int k = 0; grp[k] >= 0; ++k)
                {
                    if (!first) j += ",";
                    first = false;
                    if (grp[k] >= 100)
                    {
                        const int sn = std::clamp(grp[k] - 100, 0, kSettingSubCount - 1);
                        j += std::string("{\\"sub\\":\\"") + jesc(set_sub_name(sn)) + "\\",\\"rows\\":[";
                        for (int m = 0; kSettingSubs[sn][m] >= 0; ++m) j += (m ? "," : "") + row_json(kSettingSubs[sn][m]);
                        j += "]}";
                    }
                    else
                        j += row_json(grp[k]);
                }
                j += "]}";
            }
            j += "]}";
            set_sub_ = keep_sub;
            ppw::publish_json("settings", std::move(j));
        }''')
impl = r'''    // ================= v8.79: web panel bridge (commands and snapshots) =================
    std::array<bool, 128> web_row_tool_{};
    bool web_rows_known_ = false;
    mutable bool sr_mute_ = false;
    mutable double web_set_pub_t_ = -10.0;
    double web_games_t_ = -10.0, web_music_t_ = -10.0, web_set_t_ = -10.0;
    bool web_music_scanned_ = false;
    static std::string web_esc(const std::string &x)
    {
        std::string o;
        for (const char ch : x) { if (ch == '"' || ch == '\\') { o += '\\'; o += ch; } else if (static_cast<unsigned char>(ch) >= 0x20) o += ch; }
        return o;
    }
    void web_setting(int id, bool action, int delta, app::Feedback &feedback) // the console's own Left/Right or Cross on that row
    {
        if (id < 0 || id >= static_cast<int>(web_row_tool_.size())) return;
        if (!web_rows_known_) { InputFrame none; const int ks = settings_sel_; update_settings(none, feedback); settings_sel_ = ks; }
        const int keep_sel = settings_sel_, keep_sub = set_sub_;
        InputFrame f;
        if (action || web_row_tool_[static_cast<std::size_t>(id)]) f.pressed = action_bit(Action::confirm);
        else f.nav = delta > 0 ? Direction::right : Direction::left;
        settings_sel_ = id;
        set_sub_ = -1;
        update_settings(f, feedback);
        settings_sel_ = keep_sel;
        set_sub_ = keep_sub;
        web_set_t_ = -10.0; // republish at once
        web_set_pub_t_ = -10.0;
    }
    void web_tick(app::Feedback &feedback)
    {
        std::string c;
        while (ppw::take_cmd(c))
        {
            PPL_I("webui", "panel command: %s", c.c_str());
            std::vector<std::string> f;
            std::size_t a = 0;
            while (true) { const std::size_t b = c.find('|', a); f.push_back(c.substr(a, b == std::string::npos ? std::string::npos : b - a)); if (b == std::string::npos) break; a = b + 1; }
            const int n1 = f.size() > 1 ? std::atoi(f[1].c_str()) : -1, n2 = f.size() > 2 ? std::atoi(f[2].c_str()) : 0;
            if (f[0] == "launch" && f.size() > 1)
            {
                games_touch(f[1]);
                store_note_ = gd_launch(f[1]) ? std::string(T("Starting ", "Avvio ")) + f[1] : std::string(T("The game could not be started: ", "Il gioco non parte: ")) + f[1];
            }
            else if (f[0] == "music")
            {
                if (music_.empty()) scan_music();
                if (n1 >= 0 && n1 < static_cast<int>(music_.size())) bgm_play(n1, &feedback);
            }
            else if (f[0] == "musicscan") { scan_music(); web_music_t_ = -10.0; }
            else if (f[0] == "set") web_setting(n1, false, n2, feedback);
            else if (f[0] == "act") web_setting(n1, true, 0, feedback);
        }
        if (ppw::wanted("games") && clock_ - web_games_t_ > 5.0)
        {
            web_games_t_ = clock_;
            std::string j = "[";
            for (std::size_t i = 0; i < games_.size(); ++i)
                j += (i ? "," : "") + std::string("{\"t\":\"") + web_esc(games_[i].first) + "\",\"id\":\"" + web_esc(games_[i].second) + "\"}";
            ppw::publish_json("games", j + "]");
        }
        if (ppw::wanted("music") && clock_ - web_music_t_ > 5.0)
        {
            web_music_t_ = clock_;
            if (music_.empty() && !web_music_scanned_) { web_music_scanned_ = true; scan_music(); }
            std::string j = "[";
            for (std::size_t i = 0; i < music_.size() && i < 3000; ++i)
                j += (i ? "," : "") + std::string("{\"n\":\"") + web_esc(music_[i].first) + "\",\"p\":\"" + web_esc(music_[i].second) + "\"}";
            ppw::publish_json("music", j + "]");
        }
        if (ppw::wanted("settings") && page_ != Page::settings && clock_ - web_set_t_ > 1.0) // not on the settings page: draw them off screen
        {
            web_set_t_ = clock_;
            web_set_pub_t_ = -10.0;
            sr_mute_ = true;
            gfx::DrawList scratch;
            draw_settings(scratch);
            sr_mute_ = false;
        }
    }
'''
s = rep(s, '    // ================= v8.76: the hero - a transparent live deck with quick actions =================', impl + '    // ================= v8.76: the hero - a transparent live deck with quick actions =================')
s = rep(s, '''            dmr_tick(feedback);            // v8.73: what phones and PCs cast to the PS5''', '''            dmr_tick(feedback);            // v8.73: what phones and PCs cast to the PS5
            web_tick(feedback);            // v8.79: the web panel's commands and snapshots''')
save('src/concepts/psplay.cpp', s)
print('patch_v879_a_bridge: ok')
