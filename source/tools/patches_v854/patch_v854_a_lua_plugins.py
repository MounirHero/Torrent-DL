# v8.54 (a): catalog plugins in Lua (idea 95), liblua 5.4.6 from PacBrew
#  - src/psplay/lua_plugins.hpp: sandboxed engine (base/string/table/math/utf8 only - no io, os,
#    require, dofile, loadfile; fresh state per run; 20 s limit). API: psplay.http_get, psplay.json,
#    psplay.urlencode, psplay.log. Plugins: /data/ps_play/plugins/<name>/main.lua with list(path).
#  - Settings > System > Plugins (setting 77): the plugin list; X opens a plugin's catalog; X on an
#    item plays it or opens its folder; Circle goes back a level. Plugins run in a worker thread.
#  - An example plugin is created the first time (Big Buck Bunny, free Blender film; the file
#    explains the API).
#  - The list panel now scrolls (long catalogs; also helps the other panels).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
shutil.copyfile(os.path.join(HERE, 'files', 'lua_plugins.hpp'), os.path.join(ROOT, 'src/psplay/lua_plugins.hpp'))
m = load('Makefile')
m = rep(m, '''$(PACBREW_SYSROOT)/lib/libssh2.a \\''', '''$(PACBREW_SYSROOT)/lib/libssh2.a $(PACBREW_SYSROOT)/lib/liblua.a \\''')
save('Makefile', m)
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "ppcore/cJSON.h"            // v7.10: cataloghi Cinemeta', '#include "ppcore/cJSON.h"            // v7.10: cataloghi Cinemeta\n#include "psplay/lua_plugins.hpp"   // v8.54: Lua catalog plugins')
# setting 77
s = rep(s, '''            {T("Text size", "Dimensione del testo"), &text_size_, 0, 2, nullptr},                     // v8.40''',
        '''            {T("Text size", "Dimensione del testo"), &text_size_, 0, 2, nullptr},                     // v8.40
            {T("Plugins", "Plugin"), &tool_row_, 0, 0, kJbNames},                                     // v8.54''')
s = rep(s, '''            {20, 49, 68, 70, 71, 75, 57, 63, 21, 64, 65, 67, 69, 72, 54, 25, 27, 28, 29, -1}};  // system (network rows moved out)''',
        '''            {20, 49, 77, 68, 70, 71, 75, 57, 63, 21, 64, 65, 67, 69, 72, 54, 25, 27, 28, 29, -1}};  // system (v8.54: + plugins)''')
s = rep(s, '''        Row rows[77]; // v8.10..v8.39 + v8.40: text size''', '''        Row rows[78]; // v8.10..v8.40 + v8.54: plugins''')
s = rep(s, '''        rows[76] = {T("Text size", "Dimensione del testo"), ""}; // v8.40''', '''        rows[77] = {T("Plugins", "Plugin"), ""}; // v8.54
        std::snprintf(rows[77].value, 32, "%s", T("Open", "Apri"));
        rows[76] = {T("Text size", "Dimensione del testo"), ""}; // v8.40''')
s = rep(s, '''            else if (settings_sel_ == 73) themes_open(feedback);      // v8.35: themes''', '''            else if (settings_sel_ == 77) plugins_open(feedback);     // v8.54: Lua plugins
            else if (settings_sel_ == 73) themes_open(feedback);      // v8.35: themes''')
impl = r'''    // ================= v8.54: Lua catalog plugins =================
    std::string plug_main_;                 // main.lua of the open plugin
    std::vector<std::string> plug_stack_;   // list() paths, the last is shown
    void plugins_ensure_example()
    {
        const std::string dir = psplay::dp("/data/ps_play/plugins");
        ::mkdir(dir.c_str(), 0777);
        if (DIR *d = ::opendir(dir.c_str()))
        {
            bool any = false;
            while (dirent *e = ::readdir(d)) if (e->d_name[0] != '.') { any = true; break; }
            ::closedir(d);
            if (any) return;
        }
        const std::string ex = dir + "/example";
        ::mkdir(ex.c_str(), 0777);
        if (FILE *f = std::fopen((ex + "/main.lua").c_str(), "wb"))
        {
            std::fputs(
                "-- PS Play example plugin. Copy this folder, rename it and edit main.lua.\n"
                "-- list(path) returns items: { title, info, url } plays url; { title, info, folder } opens list(folder).\n"
                "-- Available: psplay.http_get(url) -> body, status   psplay.json(text) -> table\n"
                "--            psplay.urlencode(text)                psplay.log(text)\n"
                "-- No files and no system commands: plugins are sandboxed. A plugin is stopped after 20 seconds.\n"
                "plugin = { name = \"Example: free films\", description = \"Shows how a plugin works\" }\n"
                "\n"
                "function list(path)\n"
                "  if path == nil then\n"
                "    return {\n"
                "      { title = \"Blender open movies\", info = \"a folder\", folder = \"blender\" },\n"
                "    }\n"
                "  end\n"
                "  if path == \"blender\" then\n"
                "    return {\n"
                "      { title = \"Big Buck Bunny\", info = \"2008 - Blender Foundation\",\n"
                "        url = \"https://download.blender.org/peach/bigbuckbunny_movies/BigBuckBunny_320x180.mp4\" },\n"
                "    }\n"
                "  end\n"
                "  return {}\n"
                "end\n", f);
            std::fclose(f);
        }
    }
    void plugins_open(app::Feedback &feedback)
    {
        plugins_ensure_example();
        tool_open_ = true;
        tool_kind_ = 5;
        tool_sel_ = 0;
        plug_stack_.clear();
        {
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_.clear();
        }
        tool_state_.store(1);
        const int gen = ++tool_gen_;
        std::thread([this, gen] {
            psplay::log::thread_enter("plugins_scan");
            std::vector<ToolItem> v;
            const std::string dir = psplay::dp("/data/ps_play/plugins");
            std::vector<std::string> names;
            if (DIR *d = ::opendir(dir.c_str()))
            {
                while (dirent *e = ::readdir(d)) if (e->d_name[0] != '.') names.push_back(e->d_name);
                ::closedir(d);
            }
            std::sort(names.begin(), names.end());
            for (const auto &n : names)
            {
                const std::string main = dir + "/" + n + "/main.lua";
                struct stat st {};
                if (::stat(main.c_str(), &st) != 0) continue;
                std::string nm, desc, err;
                if (psplay::lua_plugin_info(main, nm, desc, err))
                    v.push_back({(nm.empty() ? n : nm) + (desc.empty() ? "" : "   \xC2\xB7  " + desc), main, true});
                else
                    v.push_back({n + T("  -  error: ", "  -  errore: ") + err, "", false});
            }
            if (v.empty()) v.push_back({T("No plugins in /data/ps_play/plugins", "Nessun plugin in /data/ps_play/plugins"), "", false});
            if (gen != tool_gen_.load()) return;
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_ = v;
            tool_state_.store(2);
        }).detach();
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    void plugin_run(const std::string &path)
    {
        tool_kind_ = 6;
        tool_sel_ = 0;
        {
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_.clear();
        }
        tool_state_.store(1);
        const int gen = ++tool_gen_;
        const std::string main = plug_main_;
        std::thread([this, gen, main, path] {
            psplay::log::thread_enter("plugin_run");
            std::vector<psplay::LuaItem> items;
            std::string err;
            auto http = [](const std::string &u, std::string &b) { return psplay::http_get(u, b, 4 << 20); };
            auto lg = [](const std::string &t) { PPL_I("plugin", "%s", t.c_str()); };
            const bool ok = psplay::lua_plugin_list(main, path, http, lg, items, err);
            std::vector<ToolItem> v;
            if (!ok) v.push_back({std::string(T("Plugin error: ", "Errore del plugin: ")) + err, "", false});
            for (const auto &it : items)
            {
                const std::string label = (it.folder.empty() ? "" : "\xE2\x96\xB8 ") + it.title + (it.info.empty() ? "" : "   \xC2\xB7  " + it.info);
                v.push_back({label, it.folder.empty() ? "u:" + it.url : "f:" + it.folder, it.folder.empty()});
            }
            if (ok && items.empty()) v.push_back({T("Nothing here", "Qui non c'e' nulla"), "", false});
            if (!ok) PPL_W("plugin", "%s: %s", main.c_str(), err.c_str());
            if (gen != tool_gen_.load()) return;
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_ = v;
            tool_state_.store(2);
        }).detach();
    }
    // Cross / Circle in the plugin panels; true = handled
    bool plugin_input(const InputFrame &input, app::Feedback &feedback)
    {
        if (tool_kind_ != 5 && tool_kind_ != 6) return false;
        if (input.is_pressed(Action::back))
        {
            if (tool_kind_ == 6 && plug_stack_.size() > 1) { plug_stack_.pop_back(); plugin_run(plug_stack_.back()); }
            else if (tool_kind_ == 6) plugins_open(feedback);
            else { tool_open_ = false; tool_gen_++; }
            feedback.play(audio::Cue::back, 0.8f);
            return true;
        }
        if (!input.is_pressed(Action::confirm) || tool_state_.load() != 2) return input.is_pressed(Action::confirm);
        std::string p;
        {
            std::lock_guard<std::mutex> lk(tool_mx_);
            if (tool_sel_ >= 0 && tool_sel_ < static_cast<int>(tool_items_.size())) p = tool_items_[static_cast<std::size_t>(tool_sel_)].path;
        }
        if (p.empty()) return true;
        if (tool_kind_ == 5) { plug_main_ = p; plug_stack_ = {""}; plugin_run(""); feedback.play(audio::Cue::open, 0.85f); return true; }
        if (p.rfind("f:", 0) == 0) { plug_stack_.push_back(p.substr(2)); plugin_run(p.substr(2)); feedback.play(audio::Cue::open, 0.85f); return true; }
        if (p.rfind("u:", 0) == 0 && context_.mixer) // play
        {
            const std::string url = p.substr(2);
            std::string title;
            {
                std::lock_guard<std::mutex> lk(tool_mx_);
                title = tool_items_[static_cast<std::size_t>(tool_sel_)].text;
            }
            const std::size_t dot = title.find("   \xC2\xB7");
            if (dot != std::string::npos) title.erase(dot);
            if (video_.open(url))
            {
                if (!context_.mixer->swap_stream(1, &video_.ring_)) context_.mixer->attach_stream(1, &video_.ring_);
                context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
                media_path_ = url;
                media_name_ = title;
                play_time_ = 0.0f;
                playing_ = true;
                resume_checked_ = false;
                record_history("video", title, url);
                tool_open_ = false;
                page_accent_ = accent_or(Color::rgb(0x4b8fe8));
                apply_palette(false);
                page_ = Page::video;
                feedback.play(audio::Cue::open, 0.9f);
            }
            else
                store_note_ = video_.error().empty() ? T("Cannot play this link", "Impossibile riprodurre il link") : video_.error();
        }
        return true;
    }
'''
s = rep(s, '    // ================= v8.51: network-folder form =================', impl + '    // ================= v8.51: network-folder form =================')
s = rep(s, '''        if (tool_kind_ == 4 && input.is_pressed(Action::confirm)) // v8.35: apply the selected theme''',
        '''        if (plugin_input(input, feedback)) return; // v8.54: plugin panels
        if (tool_kind_ == 4 && input.is_pressed(Action::confirm)) // v8.35: apply the selected theme''')
s = rep(s, '''                                       : tool_kind_ == 4 ? T("Themes", "Temi")''', '''                                       : tool_kind_ == 4 ? T("Themes", "Temi")
                                       : tool_kind_ == 5 ? T("Plugins", "Plugin")
                                       : tool_kind_ == 6 ? T("Plugin", "Plugin")''')
s = rep(s, '''                       tool_kind_ == 4 ? T("Up/Down: choose  \\xC2\\xB7  X: apply  \\xC2\\xB7  Circle: close",''', '''                       tool_kind_ == 5 ? T("Up/Down: choose  \\xC2\\xB7  X: open plugin  \\xC2\\xB7  Circle: close",
                                           "Su/Giu: scegli  \\xC2\\xB7  X: apri plugin  \\xC2\\xB7  Cerchio: chiudi") :
                       tool_kind_ == 6 ? T("Up/Down: choose  \\xC2\\xB7  X: play / open  \\xC2\\xB7  Circle: back",
                                           "Su/Giu: scegli  \\xC2\\xB7  X: riproduci / apri  \\xC2\\xB7  Cerchio: indietro") :
                       tool_kind_ == 4 ? T("Up/Down: choose  \\xC2\\xB7  X: apply  \\xC2\\xB7  Circle: close",''')
# scrolling list
s = rep(s, '''        float y = card.y + 140;
        for (int i = 0; i < static_cast<int>(items.size()) && y < card.y + card.h - 90; ++i)
        {''', '''        float y = card.y + 140;
        const int vis = static_cast<int>((card.h - 230) / 52); // v8.54: scroll to keep the selection visible
        const int first = std::clamp(tool_sel_ - vis + 1, 0, std::max(0, static_cast<int>(items.size()) - vis));
        for (int i = first; i < static_cast<int>(items.size()) && y < card.y + card.h - 90; ++i)
        {''')
save('src/concepts/psplay.cpp', s)
print('patch_v854_a_lua_plugins: ok')
