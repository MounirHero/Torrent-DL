# v8.50 (a): PC and NAS shared folders in the File manager (idea 15, step 2)
#  - Sources list: every configured share ("PC: host/share", password never shown) and
#    "+ Add a PC share". Adding opens the keyboard with "smb://"; "\\host\share" is accepted too.
#    Shares are kept in /data/ps_play/config/smb.txt (one smb:// address per line).
#  - Inside a share load_dir lists it with pp_smb (folders first). Going up from the share's root
#    returns to the sources (the normal "cut at the last /" would have produced smb://host, smb:/ ...).
#  - Videos and music play in the player through the Web Panel's /smb route (seeking works).
#  - Read-only: copy, delete, mark and the Options menu are disabled inside a share (a note says so).
#  - Triangle on a share in the sources removes it from the list.
#  - Also: "Accesso negato o inesistente" (Italian leftover) -> English.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
impl = r'''    // ================= v8.50: SMB shares in the File manager =================
    static bool is_smb(const std::string &p) { return p.rfind("smb://", 0) == 0; }
    std::vector<std::string> smb_shares() const
    {
        std::vector<std::string> v;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/smb.txt"), "rb"))
        {
            char ln[1200];
            while (std::fgets(ln, sizeof(ln), f))
            {
                ln[std::strcspn(ln, "\r\n")] = 0;
                if (is_smb(ln)) v.push_back(ln);
            }
            std::fclose(f);
        }
        return v;
    }
    void smb_save(const std::vector<std::string> &v)
    {
        ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/smb.txt"), "wb"))
        {
            for (const auto &u : v) std::fprintf(f, "%s\n", u.c_str());
            std::fclose(f);
        }
    }
    // "smb://user:pass@host/share/x" -> "PC: host/share/x" (no credentials on screen)
    static std::string smb_label(const std::string &u)
    {
        std::string r = u.substr(6);
        const std::size_t at = r.find('@'), sl = r.find('/');
        if (at != std::string::npos && (sl == std::string::npos || at < sl)) r = r.substr(at + 1);
        return "PC: " + r;
    }
    // the share's root: smb://[cred@]host/share
    static std::string smb_share_root(const std::string &u)
    {
        const std::size_t host_end = u.find('/', 6);
        if (host_end == std::string::npos) return u;
        const std::size_t share_end = u.find('/', host_end + 1);
        return share_end == std::string::npos ? u : u.substr(0, share_end);
    }
    void smb_load_dir()
    {
        entries_.clear();
        char *js = static_cast<char *>(std::malloc(256 * 1024));
        if (!js) return;
        pp_smb_list(files_cwd_.c_str(), js, 256 * 1024);
        std::vector<FsEntry> dirs, files;
        std::string err;
        if (cJSON *root = cJSON_Parse(js))
        {
            const cJSON *ok = cJSON_GetObjectItem(root, "ok");
            if (cJSON_IsTrue(ok))
            {
                const cJSON *items = cJSON_GetObjectItem(root, "items");
                for (int i = 0; cJSON_IsArray(items) && i < cJSON_GetArraySize(items); ++i)
                {
                    const cJSON *it = cJSON_GetArrayItem(items, i);
                    const cJSON *n = cJSON_GetObjectItem(it, "n"), *d = cJSON_GetObjectItem(it, "d"), *sz = cJSON_GetObjectItem(it, "s");
                    if (!cJSON_IsString(n)) continue;
                    FsEntry e;
                    e.name = n->valuestring;
                    e.is_dir = cJSON_IsNumber(d) && d->valueint == 1;
                    e.size = cJSON_IsNumber(sz) ? static_cast<std::uint64_t>(sz->valuedouble) : 0;
                    (e.is_dir ? dirs : files).push_back(std::move(e));
                }
            }
            else
            {
                const cJSON *e = cJSON_GetObjectItem(root, "err");
                err = cJSON_IsString(e) ? e->valuestring : "error";
            }
            cJSON_Delete(root);
        }
        else err = "no answer";
        std::free(js);
        auto by_name = [](const FsEntry &a, const FsEntry &b) { return kbd_lower(a.name) < kbd_lower(b.name); };
        std::sort(dirs.begin(), dirs.end(), by_name);
        std::sort(files.begin(), files.end(), by_name);
        if (!err.empty())
        {
            const std::string where = smb_label(files_cwd_);
            files_cwd_.clear();
            load_dir();
            FsEntry e;
            e.name = std::string(T("Cannot open ", "Impossibile aprire ")) + where + ": " + err;
            entries_.insert(entries_.begin(), std::move(e));
            PPL_W("smb", "%s: %s", where.c_str(), err.c_str());
            return;
        }
        for (auto &d : dirs) entries_.push_back(std::move(d));
        for (auto &f : files) entries_.push_back(std::move(f));
        if (entries_.empty())
        {
            FsEntry e;
            e.name = T("Empty folder", "Cartella vuota");
            entries_.push_back(std::move(e));
        }
    }
'''
s = rep(s, '    // ================= v8.47: tile Options menu =================', impl + '    // ================= v8.47: tile Options menu =================')
# roots: shares + add entry
s = rep(s, '''            if (entries_.empty())
            {
                FsEntry e;
                e.name = "No source available";
                entries_.push_back(std::move(e));
            }
            return;
        }
        DIR *dir = ::opendir(files_cwd_.c_str());''', '''            for (const std::string &u : smb_shares()) // v8.50: PC and NAS shares
            {
                FsEntry e;
                e.name = smb_label(u);
                e.is_dir = true;
                e.path = u;
                entries_.push_back(std::move(e));
            }
            if (files_mode_ == FilesMode::all || files_mode_ == FilesMode::video || files_mode_ == FilesMode::audio)
            {
                FsEntry e;
                e.name = T("+ Add a PC share", "+ Aggiungi condivisione PC");
                e.is_dir = true;
                e.path = "@smbadd";
                entries_.push_back(std::move(e));
            }
            if (entries_.empty())
            {
                FsEntry e;
                e.name = "No source available";
                entries_.push_back(std::move(e));
            }
            return;
        }
        if (is_smb(files_cwd_)) { smb_load_dir(); return; } // v8.50
        DIR *dir = ::opendir(files_cwd_.c_str());''')
s = rep(s, '''            e.name = "Accesso negato o inesistente: " + denied;''', '''            e.name = std::string(T("Access denied or missing: ", "Accesso negato o inesistente: ")) + denied; // v8.50''')
# open: the add entry; files inside a share
s = rep(s, '''                if (files_cwd_.empty() && root_target[0] == '@')
                {''', '''                if (files_cwd_.empty() && std::strcmp(root_target, "@smbadd") == 0) // v8.50: add a share
                {
                    kbd_open(63, feedback, "smb://");
                    return;
                }
                if (files_cwd_.empty() && root_target[0] == '@')
                {''')
s = rep(s, '''            if (files_cwd_.empty() && !e.is_dir)
                return; // voce informativa delle radici''', '''            if (files_cwd_.empty() && !e.is_dir)
                return; // voce informativa delle radici
            if (is_smb(files_cwd_) && !e.is_dir) // v8.50: play from a share through the Web Panel
            {
                const std::string full = files_cwd_ + "/" + e.name;
                const FType ft = fm_type(e.name, false);
                if ((ft == FType::video || ft == FType::audio) && context_.mixer)
                {
                    const std::string url = "http://127.0.0.1:2124/smb?url=" + url_enc(full);
                    if (video_.open(url))
                    {
                        if (!context_.mixer->swap_stream(1, &video_.ring_)) context_.mixer->attach_stream(1, &video_.ring_);
                        context_.mixer->set_stream_gain(1, 1.0f, 0.05f);
                        media_path_ = url;
                        media_name_ = e.name;
                        play_time_ = 0.0f;
                        playing_ = true;
                        resume_checked_ = false;
                        page_accent_ = accent_or(Color::rgb(0x4b8fe8));
                        apply_palette(false);
                        page_ = Page::video;
                        feedback.play(audio::Cue::open, 0.9f);
                    }
                    else
                        fm_flash_ = video_.error().empty() ? T("Cannot play this file", "Impossibile riprodurre il file") : video_.error();
                }
                else
                    fm_flash_ = T("From a PC share only videos and music can be opened", "Da una condivisione PC si aprono solo video e musica");
                return;
            }''')
# keyboard commit: add a share
s = rep(s, '''        if (kbd_target_ == 61) // v8.23: set or remove the parental PIN''', '''        if (kbd_target_ == 63) // v8.50: add a PC share
        {
            std::string u = q;
            while (!u.empty() && u.back() == ' ') u.pop_back();
            if (u.rfind("\\\\\\\\", 0) == 0) // \\\\host\\share -> smb://host/share
            {
                u = "smb://" + u.substr(2);
                for (char &c : u) if (c == '\\\\') c = '/';
            }
            const std::size_t slash = u.find('/', 6);
            if (!is_smb(u) || slash == std::string::npos || slash + 1 >= u.size())
            {
                fm_flash_ = T("Write it as smb://user:password@PC-ADDRESS/SHARE", "Scrivi smb://utente:password@INDIRIZZO-PC/CONDIVISIONE");
                return;
            }
            while (u.size() > 7 && u.back() == '/') u.pop_back();
            auto v = smb_shares();
            if (std::find(v.begin(), v.end(), u) == v.end()) v.push_back(u);
            smb_save(v);
            fm_flash_ = std::string(T("Share added: ", "Condivisione aggiunta: ")) + smb_label(u);
            if (page_ == Page::files && files_cwd_.empty()) load_dir();
            return;
        }
        if (kbd_target_ == 61) // v8.23: set or remove the parental PIN''')
# up: from a share's root back to the sources
s = rep(s, '''                const std::size_t slash = files_cwd_.rfind('/');
                fm_focus_name_ = files_cwd_.substr(slash + 1); // v7.9: fuoco sulla cartella lasciata
                files_cwd_ = slash == 0 ? "" : files_cwd_.substr(0, slash);''', '''                const std::size_t slash = files_cwd_.rfind('/');
                fm_focus_name_ = files_cwd_.substr(slash + 1); // v7.9: fuoco sulla cartella lasciata
                if (is_smb(files_cwd_) && files_cwd_ == smb_share_root(files_cwd_)) // v8.50
                {
                    fm_focus_name_ = smb_label(files_cwd_);
                    files_cwd_.clear();
                }
                else
                    files_cwd_ = slash == 0 ? "" : files_cwd_.substr(0, slash);''')
# read-only inside a share; Triangle on a share in the sources removes it
s = rep(s, '''        if (files_mode_ == FilesMode::all && !fm_menu_.is_open() && !fm_dialog_.is_open() && !fm_prompt_.is_open()) // v8.41''', '''        if (!fm_menu_.is_open() && !fm_dialog_.is_open() && !fm_prompt_.is_open()) // v8.50: SMB shares
        {
            if (is_smb(files_cwd_) && (input.is_pressed(Action::west) || input.is_pressed(Action::north) ||
                                       input.is_pressed(Action::menu) || input.is_pressed(Action::page_prev) ||
                                       input.is_pressed(Action::page_next) || input.is_pressed(Action::jump_next)))
            {
                fm_flash_ = T("PC shares are read-only here: open videos and music with X",
                              "Le condivisioni PC qui sono in sola lettura: apri video e musica con X");
                return;
            }
            if (files_cwd_.empty() && input.is_pressed(Action::north) && files_sel_ >= 0 &&
                files_sel_ < static_cast<int>(entries_.size()) && is_smb(entries_[static_cast<std::size_t>(files_sel_)].path))
            {
                const std::string u = entries_[static_cast<std::size_t>(files_sel_)].path;
                auto v = smb_shares();
                v.erase(std::remove(v.begin(), v.end(), u), v.end());
                smb_save(v);
                fm_flash_ = std::string(T("Share removed: ", "Condivisione rimossa: ")) + smb_label(u);
                load_dir();
                feedback.play(audio::Cue::toggle, 0.85f);
                return;
            }
        }
        if (files_mode_ == FilesMode::all && !fm_menu_.is_open() && !fm_dialog_.is_open() && !fm_prompt_.is_open()) // v8.41''')
if '#include "ppcore/pp_smb.h"' not in s:
    s = s.replace('#include "ppcore/pp_disk.h" // v8.32', '#include "ppcore/pp_disk.h" // v8.32\n#include "ppcore/pp_smb.h" // v8.50', 1)
save('src/concepts/psplay.cpp', s)
print('patch_v850_a_smb_fm: ok')
