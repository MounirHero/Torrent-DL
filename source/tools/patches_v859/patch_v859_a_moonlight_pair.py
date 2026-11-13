# v8.59 (a): Moonlight, step 1 of 2 - pairing with the PC and its game list (idea 75)
#  - src/ppcore/pp_gamestream.c: the GameStream control protocol that moonlight-common-c does not
#    contain (console certificate, 5-phase PIN pairing with the PC's signature and hash checked,
#    server info, app list over https with the client certificate).
#  - third_party/prebuilt/libmoonlight.a (tools/libbuild/build_moonlight.sh: moonlight-common-c + its ENet
#    fork + nanors) and src/moonlight/Limelight.h. Linked now (one reference) so the import and module
#    guards check it already; streaming itself comes in v8.60.
#  - Settings > Network > Moonlight (PC games) (setting 82): your PCs; "+ Add a PC"; X on a PC not
#    paired shows a 4-digit PIN to type in Sunshine and pairs; X on a paired PC lists its games;
#    Square removes a PC. Files in /data/ps_play/config/moonlight/.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
F = os.path.join(HERE, 'files')
for f in ('pp_gamestream.c', 'pp_gamestream.h'):
    shutil.copyfile(os.path.join(F, f), os.path.join(ROOT, 'src/ppcore', f))
os.makedirs(os.path.join(ROOT, 'src/moonlight'), exist_ok=True)
shutil.copyfile(os.path.join(F, 'Limelight.h'), os.path.join(ROOT, 'src/moonlight/Limelight.h'))
shutil.copyfile(os.path.join(F, 'libmoonlight.a'), os.path.join(ROOT, 'third_party/prebuilt/libmoonlight.a'))
m = load('Makefile')
m = rep(m, '''third_party/prebuilt/libespeak-ng.a \\''', '''third_party/prebuilt/libespeak-ng.a third_party/prebuilt/libmoonlight.a \\''')
save('Makefile', m)
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/speech.hpp"        // v8.58: screen reader', '''#include "psplay/speech.hpp"        // v8.58: screen reader
#include "ppcore/pp_gamestream.h"   // v8.59: Moonlight pairing / app list
extern "C" const char *LiGetLaunchUrlQueryParameters(void); // v8.59: moonlight-common-c (streaming in v8.60)''')
s = rep(s, '''            {T("Screen reader", "Lettore dello schermo"), &tool_row_, 0, 0, kJbNames},                 // v8.58''',
        '''            {T("Screen reader", "Lettore dello schermo"), &tool_row_, 0, 0, kJbNames},                 // v8.58
            {T("Moonlight (PC games)", "Moonlight (giochi del PC)"), &tool_row_, 0, 0, kJbNames},         // v8.59''')
s = rep(s, '''            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, 78, 79, 80, -1},   // v8.47 NETWORK (v8.55 AcoustID, v8.56 RetroAchievements, v8.57 VNC)''',
        '''            {62, 24, 58, 59, 60, 61, 66, 55, 30, 22, 78, 79, 80, 82, -1},   // v8.47 NETWORK (v8.55 AcoustID, v8.56 RA, v8.57 VNC, v8.59 Moonlight)''')
s = rep(s, '''        Row rows[82]; // v8.10..v8.57 + v8.58: screen reader''', '''        Row rows[83]; // v8.10..v8.58 + v8.59: Moonlight''')
s = rep(s, '''        rows[81] = {T("Screen reader", "Lettore dello schermo"), ""}; // v8.58 (Yes/No -> ON/OFF pill)''', '''        rows[82] = {T("Moonlight (PC games)", "Moonlight (giochi del PC)"), ""}; // v8.59
        std::snprintf(rows[82].value, 32, "%s", T("Open", "Apri"));
        rows[81] = {T("Screen reader", "Lettore dello schermo"), ""}; // v8.58 (Yes/No -> ON/OFF pill)''')
s = rep(s, '''            else if (settings_sel_ == 81) sr_toggle(feedback);         // v8.58: screen reader''', '''            else if (settings_sel_ == 82) ml_open(feedback);           // v8.59: Moonlight
            else if (settings_sel_ == 81) sr_toggle(feedback);         // v8.58: screen reader''')
s = rep(s, '''        if (kbd_target_ == 75) { vnc_.type_text(q); return; } // v8.57: text to the PC''', '''        if (kbd_target_ == 75) { vnc_.type_text(q); return; } // v8.57: text to the PC
        if (kbd_target_ == 76) // v8.59: Moonlight - add a PC by address
        {
            std::string a = q;
            while (!a.empty() && a.back() == ' ') a.pop_back();
            while (!a.empty() && a.front() == ' ') a.erase(0, 1);
            if (!a.empty())
            {
                auto v = ml_hosts();
                if (std::find(v.begin(), v.end(), a) == v.end()) v.push_back(a);
                ml_save(v);
            }
            if (tool_open_ && tool_kind_ == 7) ml_list_pcs();
            return;
        }''')
impl = r'''    // ================= v8.59: Moonlight - pairing and game list (streaming in v8.60) =================
    std::string ml_host_;                 // PC being paired / browsed
    std::atomic<bool> ml_busy_{false};
    std::string ml_dir() const { return psplay::dp("/data/ps_play/config/moonlight"); }
    std::vector<std::string> ml_hosts() const
    {
        std::vector<std::string> v;
        if (FILE *f = std::fopen((ml_dir() + "/hosts.txt").c_str(), "rb"))
        {
            char ln[256];
            while (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\r\n")] = 0; if (ln[0]) v.push_back(ln); }
            std::fclose(f);
        }
        return v;
    }
    void ml_save(const std::vector<std::string> &v)
    {
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        ::mkdir(ml_dir().c_str(), 0777);
        if (FILE *f = std::fopen((ml_dir() + "/hosts.txt").c_str(), "wb")) { for (const auto &h : v) std::fprintf(f, "%s\n", h.c_str()); std::fclose(f); }
    }
    void ml_open(app::Feedback &feedback)
    {
        tool_open_ = true;
        ml_list_pcs();
        PPL_I("moonlight", "streaming library linked (%s)", LiGetLaunchUrlQueryParameters());
        feedback.play(audio::Cue::modal_open, 0.85f);
    }
    // the PCs, each with its name and whether it is paired (asked in the background)
    void ml_list_pcs()
    {
        tool_kind_ = 7;
        tool_sel_ = 0;
        { std::lock_guard<std::mutex> lk(tool_mx_); tool_items_.clear(); }
        tool_state_.store(1);
        const int gen = ++tool_gen_;
        const std::string dir = ml_dir();
        const auto hosts = ml_hosts();
        std::thread([this, gen, dir, hosts] {
            psplay::log::thread_enter("ml_pcs");
            ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
            std::vector<ToolItem> v;
            if (pp_gs_init(dir.c_str()) != 0) v.push_back({T("Cannot create the console certificate", "Impossibile creare il certificato della console"), "", false});
            for (const auto &h : hosts)
            {
                pp_gs_info in{};
                char err[200] = "";
                std::string t;
                if (pp_gs_serverinfo(h.c_str(), pp_gs_is_paired_file(h.c_str()), &in, err, sizeof(err)) == 0)
                    t = std::string(in.hostname[0] ? in.hostname : h.c_str()) + "  (" + h + ")   \xC2\xB7  " +
                        (in.paired ? T("paired", "abbinato") : T("not paired - X to pair", "non abbinato - X per abbinare"));
                else
                    t = h + "   \xC2\xB7  " + T("not reachable: ", "non raggiungibile: ") + err;
                v.push_back({t, "pc:" + h, true});
            }
            v.push_back({T("+ Add a PC (its address)", "+ Aggiungi un PC (il suo indirizzo)"), "add:", true});
            if (gen != tool_gen_.load()) return;
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_ = v;
            tool_state_.store(2);
        }).detach();
    }
    void ml_pair(const std::string &host)
    {
        if (ml_busy_.exchange(true)) return;
        char pin[5];
        std::snprintf(pin, sizeof(pin), "%04u", static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count() % 10000));
        const std::string p = pin;
        {
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_ = {{std::string(T("PIN: ", "PIN: ")) + p, "", true},
                           {std::string(T("On the PC open Sunshine (https://", "Sul PC apri Sunshine (https://")) + host + ":47990) > PIN, " + T("and type it there", "e inseriscilo li'"), "", false},
                           {T("(GeForce Experience shows its own PIN box)", "(GeForce Experience mostra da solo la finestra del PIN)"), "", false}};
        }
        tool_state_.store(1);
        const int gen = ++tool_gen_;
        const std::string dir = ml_dir();
        std::thread([this, gen, host, p, dir] {
            psplay::log::thread_enter("ml_pair");
            pp_gs_init(dir.c_str());
            char err[300] = "";
            const int r = pp_gs_pair(host.c_str(), p.c_str(), err, sizeof(err));
            PPL_I("moonlight", "pair %s: %s %s", host.c_str(), r == 0 ? "ok" : "failed", err);
            ml_busy_.store(false);
            if (gen != tool_gen_.load()) return;
            store_note_ = r == 0 ? T("Paired with the PC", "Abbinato al PC") : std::string(T("Pairing failed: ", "Abbinamento fallito: ")) + err;
            if (r == 0) ml_list_games(host); else ml_list_pcs();
        }).detach();
    }
    void ml_list_games(const std::string &host)
    {
        ml_host_ = host;
        tool_kind_ = 8;
        tool_sel_ = 0;
        { std::lock_guard<std::mutex> lk(tool_mx_); tool_items_.clear(); }
        tool_state_.store(1);
        const int gen = ++tool_gen_;
        const std::string dir = ml_dir();
        std::thread([this, gen, host, dir] {
            psplay::log::thread_enter("ml_apps");
            pp_gs_init(dir.c_str());
            std::vector<ToolItem> v;
            char *js = static_cast<char *>(std::malloc(64 * 1024));
            char err[200] = "";
            const int n = js ? pp_gs_applist(host.c_str(), js, 64 * 1024, err, sizeof(err)) : -1;
            if (n < 0) v.push_back({std::string(T("Cannot read the games: ", "Impossibile leggere i giochi: ")) + err, "", false});
            else if (cJSON *a = cJSON_Parse(js))
            {
                for (int i = 0; i < cJSON_GetArraySize(a); ++i)
                {
                    const cJSON *it = cJSON_GetArrayItem(a, i);
                    const cJSON *nm = cJSON_GetObjectItem(it, "n"), *id = cJSON_GetObjectItem(it, "id");
                    if (cJSON_IsString(nm) && cJSON_IsNumber(id)) v.push_back({nm->valuestring, "app:" + std::to_string(id->valueint), true});
                }
                cJSON_Delete(a);
            }
            std::free(js);
            if (v.empty()) v.push_back({T("No games on this PC", "Nessun gioco su questo PC"), "", false});
            if (gen != tool_gen_.load()) return;
            std::lock_guard<std::mutex> lk(tool_mx_);
            tool_items_ = v;
            tool_state_.store(2);
        }).detach();
    }
    bool ml_input(const InputFrame &input, app::Feedback &feedback)
    {
        if (tool_kind_ != 7 && tool_kind_ != 8) return false;
        if (input.is_pressed(Action::back))
        {
            if (tool_kind_ == 8) ml_list_pcs(); else { tool_open_ = false; tool_gen_++; }
            feedback.play(audio::Cue::back, 0.8f);
            return true;
        }
        std::string p;
        {
            std::lock_guard<std::mutex> lk(tool_mx_);
            if (tool_sel_ >= 0 && tool_sel_ < static_cast<int>(tool_items_.size())) p = tool_items_[static_cast<std::size_t>(tool_sel_)].path;
        }
        if (tool_kind_ == 7 && input.is_pressed(Action::west) && p.rfind("pc:", 0) == 0) // Square: remove the PC
        {
            const std::string h = p.substr(3);
            auto v = ml_hosts();
            v.erase(std::remove(v.begin(), v.end(), h), v.end());
            ml_save(v);
            std::remove((ml_dir() + "/" + h + ".crt").c_str());
            store_note_ = std::string(T("Removed: ", "Rimosso: ")) + h;
            ml_list_pcs();
            feedback.play(audio::Cue::toggle, 0.85f);
            return true;
        }
        if (!input.is_pressed(Action::confirm)) return input.is_pressed(Action::west);
        if (tool_state_.load() != 2 || p.empty()) return true;
        if (p == "add:") { kbd_open(76, feedback, ""); return true; }
        if (p.rfind("pc:", 0) == 0)
        {
            const std::string h = p.substr(3);
            if (pp_gs_is_paired_file(h.c_str())) ml_list_games(h); else ml_pair(h);
            feedback.play(audio::Cue::open, 0.85f);
            return true;
        }
        if (p.rfind("app:", 0) == 0)
        {
            store_note_ = T("Playing PC games arrives in the next version (v8.60): pairing and the game list are ready",
                            "Giocare ai giochi del PC arriva nella prossima versione (v8.60): abbinamento ed elenco giochi sono pronti");
            return true;
        }
        return true;
    }
'''
s = rep(s, '    // ================= v8.58: screen reader =================', impl + '    // ================= v8.58: screen reader =================')
s = rep(s, '''        if (plugin_input(input, feedback)) return; // v8.54: plugin panels''', '''        if (ml_input(input, feedback)) return;     // v8.59: Moonlight panels
        if (plugin_input(input, feedback)) return; // v8.54: plugin panels''')
s = rep(s, '''                                       : tool_kind_ == 6 ? T("Plugin", "Plugin")''', '''                                       : tool_kind_ == 6 ? T("Plugin", "Plugin")
                                       : tool_kind_ == 7 ? T("Moonlight - your PCs", "Moonlight - i tuoi PC")
                                       : tool_kind_ == 8 ? T("Moonlight - games", "Moonlight - giochi")''')
s = rep(s, '''                       tool_kind_ == 5 ? T("Up/Down: choose  \\xC2\\xB7  X: open plugin  \\xC2\\xB7  Circle: close",''', '''                       tool_kind_ == 7 ? T("X: pair / open games  \\xC2\\xB7  Square: remove PC  \\xC2\\xB7  Circle: close",
                                           "X: abbina / apri giochi  \\xC2\\xB7  Quadrato: rimuovi PC  \\xC2\\xB7  Cerchio: chiudi") :
                       tool_kind_ == 8 ? T("Up/Down: choose  \\xC2\\xB7  Circle: back to the PCs",
                                           "Su/Giu: scegli  \\xC2\\xB7  Cerchio: torna ai PC") :
                       tool_kind_ == 5 ? T("Up/Down: choose  \\xC2\\xB7  X: open plugin  \\xC2\\xB7  Circle: close",''')
save('src/concepts/psplay.cpp', s)
# moonlight-common-c / ENet use in6addr_any (the all-zero IPv6 address). On the PS5 it is data exported by
# libSceNet only: resolving it there added libSceNet.sprx to the modules needed at start (the module guard
# stopped the build). Defining the standard constant here keeps the module list unchanged.
sh = load('src/ppcore/ppcore_shims.c')
sh += '''

/* v8.59: the all-zero IPv6 address, as in every libc (IN6ADDR_ANY_INIT). Used by moonlight-common-c/ENet;
 * on the PS5 only libSceNet exports it, which would add libSceNet.sprx to the modules needed at start. */
#include <netinet/in.h>
const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
'''
save('src/ppcore/ppcore_shims.c', sh)
print('patch_v859_a_moonlight_pair: ok')
