# v7.15: collegamento del WebUI dell'ELF all'app
#  - comandi dal telefono (pp_webui_poll): riproduci URL, magnet, pausa, stop, seek, home,
#    addon Stremio, lista M3U, URL EPG, chiave OpenSubtitles, ricarica liste
#  - stato del player per il WebUI (pp_webui_set_status), anche per la musica in sottofondo
#  - istantanee per il server (Payload Store, shop, file recenti, colore) ogni 2 s
#  - richieste dal telefono sul Payload Store eseguite dal thread dell'app
#  - canali IPTV locali pubblicati al caricamento (g_iptv dell'ELF)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
P = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(P, encoding='utf-8').read()
def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:80], s.count(old))
    s = s.replace(old, new)

rep('''#include "psplay/pkg_meta.hpp"       // v7.14: metadati PKG dall'ELF''',
    '''#include "psplay/pkg_meta.hpp"       // v7.14: metadati PKG dall'ELF
#include "ppcore/ppcore_webui_glue.hpp" // v7.15: WebUI completo dell'ELF
#include "ppcore/pp_webui.h"''')

rep('''        bgm_tick();        // v7.14: musica in sottofondo''',
    '''        bgm_tick();        // v7.14: musica in sottofondo
        webui_tick(feedback); // v7.15: comandi e stato del WebUI dell'ELF''')

rep('''            for (int i = 0; i < n; ++i)
                add(from_pp(arr[i]));
            std::free(arr);''', '''            for (int i = 0; i < n; ++i)
                add(from_pp(arr[i]));
            ppw::publish_iptv(arr, n); // v7.15: canali per il WebUI (g_iptv dell'ELF)
            std::free(arr);''')

rep('''    // ================= v7.14: musica in sottofondo (come g_bg_music dell'ELF) =================''', r'''    // ================= v7.15: WebUI completo dell'ELF (porta 2124) =================

    void webui_cmd_file(const std::string &cmd)
    {
        // stessa via del Web Panel precedente: poll_player_cmd() lo esegue al frame dopo
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/player_cmd.txt"), "wb"))
        {
            std::fputs(cmd.c_str(), f);
            std::fclose(f);
        }
    }

    static void write_text(const std::string &path, const std::string &text, bool append)
    {
        if (FILE *f = std::fopen(path.c_str(), append ? "ab" : "wb"))
        {
            std::fputs(text.c_str(), f);
            std::fclose(f);
        }
    }

    void webui_tick(app::Feedback &feedback)
    {
        if (!webpanel_.running())
            return;
        // ---- comandi dal telefono
        pp_webui_cmd c;
        int guard = 0;
        while (guard++ < 16 && pp_webui_poll(&c))
        {
            const std::string arg = c.arg;
            PPL_I("webui", "comando %d %.120s", c.type, arg.c_str());
            const std::string cfg = psplay::data_root() + "/config";
            switch (c.type)
            {
            case PP_WEBUI_CMD_PLAY:
                webui_cmd_file("play|" + arg + "|" + arg.substr(arg.rfind('/') + 1));
                break;
            case PP_WEBUI_CMD_MAGNET:
                tr_start_magnet(arg, feedback);
                break;
            case PP_WEBUI_CMD_PAUSE:
                if (bgm_on_)
                    video_.set_paused(!video_.paused());
                else
                    webui_cmd_file("pause");
                break;
            case PP_WEBUI_CMD_STOP:
                if (bgm_on_)
                    bgm_stop();
                else
                    webui_cmd_file("stop");
                break;
            case PP_WEBUI_CMD_SEEK:
                video_.seek_rel(std::atof(arg.c_str()));
                break;
            case PP_WEBUI_CMD_HOME:
                if (page_ != Page::home)
                    close_page(feedback);
                break;
            case PP_WEBUI_CMD_STREMIO_ADDON:
                sx_add_addon(arg);
                break;
            case PP_WEBUI_CMD_M3U_URL:
                ::mkdir(cfg.c_str(), 0777);
                write_text(cfg + "/iptv_m3u.txt", arg + "\n", true);
                store_note_ = "Lista IPTV aggiunta dal telefono: si carica aprendo IPTV";
                break;
            case PP_WEBUI_CMD_EPG_URL:
                ::mkdir((psplay::data_root() + "/iptv").c_str(), 0777);
                write_text(psplay::data_root() + "/iptv/epg_url.txt", arg + "\n", false);
                store_note_ = "URL EPG impostato dal telefono";
                break;
            case PP_WEBUI_CMD_OPENSUB_KEY:
                ::mkdir(cfg.c_str(), 0777);
                write_text(cfg + "/opensubtitles.key", arg + "\n", false);
                break;
            case PP_WEBUI_CMD_RELOAD_IPTV:
            case PP_WEBUI_CMD_RELOAD_ADDONS:
                store_note_ = "Liste aggiornate: si ricaricano riaprendo la pagina";
                break;
            default:
                PPL_W("webui", "comando %d non gestito nell'app nativa", c.type);
                break;
            }
        }
        // ---- stato del player (pagina "Remote" del WebUI)
        if (bgm_on_)
            pp_webui_set_status(bgm_name_.c_str(), !video_.paused(), video_.position(), video_.duration());
        else if (page_ == Page::video)
            pp_webui_set_status(media_name_.c_str(), !video_.paused(), video_.position(), video_.duration());
        else
            pp_webui_set_status("", 0, 0.0, 0.0);
        // ---- richieste sul Payload Store (eseguite qui, sul thread dell'app)
        for (int r : ppw::take_requests())
        {
            ph_.set_root(psplay::data_root());
            if (r < 0)
                ph_.update_all();
            else
                ph_.download(r);
            ph_bg_ = true; // hub_tick() raccoglie i risultati anche senza aver aperto l'Hub
            ph_dirty_ = true;
        }
        // ---- istantanee per il server, ogni 2 s
        webui_pub_ += fm_dt_;
        if (webui_pub_ < 2.0f)
            return;
        webui_pub_ = 0.0f;
        {
            ph_.set_root(psplay::data_root());
            std::vector<ppw::StoreRow> rows;
            const auto &items = ph_.items();
            for (int i = 0; i < static_cast<int>(items.size()); ++i)
            {
                const auto &it = items[static_cast<std::size_t>(i)];
                rows.push_back({it.name, it.url, it.ver, it.cat, psplay::PayloadHub::store_file(it), ph_.installed(i),
                                ph_.update_avail(i)});
            }
            ppw::publish_store(std::move(rows), ph_.updates_count());
        }
        {
            std::vector<std::vector<ppw::ShopRow>> sec(5);
            for (const ShopCatalog &cat : catalogs_)
            {
                int si = -1;
                for (int k = 0; k < 5; ++k)
                    if (cat.section == kSections[k])
                        si = k;
                auto m = shop_mem_.find(cat.url);
                if (si < 0 || m == shop_mem_.end())
                    continue;
                for (const StoreItem &it : m->second)
                {
                    ppw::ShopRow row;
                    row.title = it.name;
                    row.poster = it.poster;
                    if (!it.url.empty())
                        row.links.push_back({"Download", it.url});
                    for (const auto &mi : it.mirrors)
                        row.links.push_back(mi);
                    sec[static_cast<std::size_t>(si)].push_back(std::move(row));
                }
            }
            ppw::publish_shop(std::move(sec));
        }
        {
            std::vector<std::string> rec;
            for (auto it = history_.rbegin(); it != history_.rend() && rec.size() < 50; ++it)
                rec.push_back(it->second);
            ppw::publish_recent(std::move(rec));
        }
        ppw::set_accent(0xff000000u | (static_cast<std::uint32_t>(page_accent_.r * 255) << 16) |
                        (static_cast<std::uint32_t>(page_accent_.g * 255) << 8) |
                        static_cast<std::uint32_t>(page_accent_.b * 255));
    }

    // ================= v7.14: musica in sottofondo (come g_bg_music dell'ELF) =================''')

rep('''    void hub_tick()
    {
        if (!ph_started_)
            return;''', '''    void hub_tick()
    {
        if (!ph_started_ && !ph_bg_) // v7.15: anche per le richieste dal WebUI
            return;''')

rep('''    // v7.14: musica, galleria, PKG
    ui::ListView music_list_, pkg_list_;''', '''    float webui_pub_ = 1.5f; // v7.15: istantanee per il WebUI
    bool ph_bg_ = false;     // v7.15: Payload Hub usato dal WebUI senza aprire la pagina
    // v7.14: musica, galleria, PKG
    ui::ListView music_list_, pkg_list_;''')

io.open(P, 'w', encoding='utf-8').write(s)

V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.014"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.014"', '"contentVersion": "01.007.015"'))
s2 = io.open(P, encoding='utf-8').read()
assert s2.count('psplay::log::init("PS Play Native GL v7.14");') == 1
io.open(P, 'w', encoding='utf-8').write(s2.replace('psplay::log::init("PS Play Native GL v7.14");',
                                                   'psplay::log::init("PS Play Native GL v7.15");'))
print('patch_v715_c: ok')
