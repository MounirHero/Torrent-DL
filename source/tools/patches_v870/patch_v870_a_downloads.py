# v8.70 (a): download folder, preferred mirror, and copying from PC shares to the console.
#  - psplay::dl_dir(): the download folder from config/download_dir.txt (both kDir() use it); falls back to
#    /data/ps_play/downloads when the chosen USB drive is missing.
#  - Settings > Network > Downloads gains "Download folder" (Console or USB 1-4 -> /mnt/usbN/ps_play/downloads; a missing
#    drive is refused) and "Preferred mirror" (Fastest = the v8.39 speed test, or 1fichier, MediaFire, Google Drive, Mega,
#    Pixeldrain, GoFile: when a Shop item has that mirror it starts there without the test).
#  - File manager: on a PC share (SMB, NFS, SFTP through the Web Panel routes; FTP directly) Square copies the selected file
#    to the console's download folder (followed in Downloads). Shares stay read-only for writing.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
d = load('src/psplay/download.hpp')
d = rep(d, '''// v7.13: motore v5-v7.12, sostituito dall'adattatore Downloader qui sotto''', '''// v8.70: the download folder chosen in Settings (config/download_dir.txt), default /data/ps_play/downloads
inline std::string &dl_dir_cache() { static std::string s; return s; }
inline const char *dl_dir()
{
    std::string &s = dl_dir_cache();
    if (s.empty())
    {
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/download_dir.txt"), "rb"))
        {
            char ln[512] = "";
            if (std::fgets(ln, sizeof(ln), f)) { ln[std::strcspn(ln, "\\r\\n")] = 0; s = ln; }
            std::fclose(f);
        }
        if (s.rfind("/mnt/usb", 0) == 0) // the drive must be there
        {
            const std::string drive = s.substr(0, 9); // /mnt/usbN
            struct stat st {};
            if (::stat(drive.c_str(), &st) != 0) s.clear();
            else { ::mkdir((drive + "/ps_play").c_str(), 0755); ::mkdir(s.c_str(), 0755); }
        }
        if (s.empty()) s = psplay::dp("/data/ps_play/downloads");
    }
    return s.c_str();
}
// v7.13: motore v5-v7.12, sostituito dall'adattatore Downloader qui sotto''')
d = rep(d, '''    static const char *kDir() { return psplay::dp("/data/ps_play/downloads"); }''', '''    static const char *kDir() { return psplay::dl_dir(); } // v8.70''', 2)
save('src/psplay/download.hpp', d)
s = load('src/concepts/psplay.cpp')
# settings 85 (download folder), 86 (preferred mirror) in Network > Downloads
s = rep(s, '''            {T("Screensaver photos", "Foto dello screensaver"), &saver_src_, 0, 4, nullptr},                     // v8.69''', '''            {T("Screensaver photos", "Foto dello screensaver"), &saver_src_, 0, 4, nullptr},                     // v8.69
            {T("Download folder", "Cartella dei download"), &dl_dir_sel_, 0, 4, nullptr},                       // v8.70
            {T("Preferred mirror", "Mirror preferito"), &mirror_pref_, 0, 6, nullptr},                          // v8.70''')
s = rep(s, '''        {45, 49, 57, 59, 60, 61, -1},       // 104 Downloads''', '''        {45, 85, 86, 49, 57, 59, 60, 61, -1}, // 104 Downloads (v8.70: + folder, mirror)''')
s = rep(s, '''        Row rows[85]; // v8.10..v8.61 + v8.69: screensaver photos''', '''        Row rows[87]; // v8.10..v8.69 + v8.70: download folder, preferred mirror''')
s = rep(s, '''        rows[84] = {T("Screensaver photos", "Foto dello screensaver"), ""}; // v8.69''', '''        rows[85] = {T("Download folder", "Cartella dei download"), ""}; // v8.70
        std::snprintf(rows[85].value, 32, "%s", dl_dir_sel_ == 0 ? T("Console", "Console") : ("USB " + std::to_string(dl_dir_sel_)).c_str());
        rows[86] = {T("Preferred mirror", "Mirror preferito"), ""}; // v8.70
        std::snprintf(rows[86].value, 32, "%s", mirror_pref_ == 0 ? T("Fastest (automatic)", "Il piu' veloce (automatico)") : kMirrorNames[std::clamp(mirror_pref_, 0, 6)]);
        rows[84] = {T("Screensaver photos", "Foto dello screensaver"), ""}; // v8.69''')
s = rep(s, '''            if (settings_sel_ == 84) // v8.69: screensaver photo sources (rescanned)''', '''            if (settings_sel_ == 85) // v8.70: download folder (a missing USB drive is refused)
            {
                std::string dir = "/data/ps_play/downloads";
                if (dl_dir_sel_ > 0)
                {
                    const std::string drive = "/mnt/usb" + std::to_string(dl_dir_sel_ - 1);
                    struct stat dst {};
                    if (::stat(drive.c_str(), &dst) != 0)
                    {
                        store_note_ = std::string(T("No USB drive in ", "Nessuna chiavetta USB in ")) + drive;
                        dl_dir_sel_ = 0;
                    }
                    else dir = drive + "/ps_play/downloads";
                }
                if (FILE *df = std::fopen(psplay::dp("/data/ps_play/config/download_dir.txt"), "wb")) { std::fprintf(df, "%s\\n", dir.c_str()); std::fclose(df); }
                psplay::dl_dir_cache().clear();
                if (store_note_.empty() || dl_dir_sel_ > 0) store_note_ = std::string(T("Downloads go to ", "I download vanno in ")) + psplay::dl_dir();
            }
            if (settings_sel_ == 86) // v8.70: preferred mirror
                if (FILE *mf = std::fopen(psplay::dp("/data/ps_play/config/mirror_pref.txt"), "wb")) { std::fprintf(mf, "%d\\n", mirror_pref_); std::fclose(mf); }
            if (settings_sel_ == 84) // v8.69: screensaver photo sources (rescanned)''')
s = rep(s, '''            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/saver_src.txt"), "rb")) // v8.69''', '''            if (FILE *mf = std::fopen(psplay::dp("/data/ps_play/config/mirror_pref.txt"), "rb")) // v8.70
            { int v = 0; if (std::fscanf(mf, "%d", &v) == 1) mirror_pref_ = std::clamp(v, 0, 6); std::fclose(mf); }
            {
                const std::string dd = psplay::dl_dir(); // v8.70: which choice the saved folder is
                dl_dir_sel_ = dd.rfind("/mnt/usb", 0) == 0 && dd.size() > 8 ? std::clamp(dd[8] - '0' + 1, 0, 4) : 0;
            }
            if (FILE *sf = std::fopen(psplay::dp("/data/ps_play/config/saver_src.txt"), "rb")) // v8.69''')
s = rep(s, '''    int saver_src_ = 0; // v8.69: 0 everything, 1 gallery, 2 games, 3 shop, 4 gallery + games''', '''    int saver_src_ = 0; // v8.69: 0 everything, 1 gallery, 2 games, 3 shop, 4 gallery + games
    int dl_dir_sel_ = 0, mirror_pref_ = 0; // v8.70
    static constexpr const char *kMirrorNames[7] = {"", "1fichier", "MediaFire", "Google Drive", "Mega", "Pixeldrain", "GoFile"};
    static constexpr const char *kMirrorKeys[7] = {"", "1fichier", "mediafire", "drive.google", "mega.nz", "pixeldrain", "gofile"};''')
# preferred mirror in the Shop
s = rep(s, '''                    if (item.mirrors.size() > 1) // v8.39: time the mirrors, start on the fastest
                    {''', '''                    if (item.mirrors.size() > 1 && mirror_pref_ > 0) // v8.70: the preferred mirror, when the item has it
                    {
                        std::string pick;
                        for (const auto &m : item.mirrors)
                        {
                            std::string low = m.first + " " + m.second;
                            for (char &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                            if (low.find(kMirrorKeys[mirror_pref_]) != std::string::npos) { pick = m.second; break; }
                        }
                        if (!pick.empty())
                        {
                            pp_webui_set_clip(pick.c_str());
                            start_download(item.name, pick, psplay::Downloader::kDir());
                            store_note_ = std::string(T("Downloading from your preferred mirror: ", "Download dal mirror preferito: ")) + kMirrorNames[mirror_pref_];
                            pl_session_.push_back(item.name + "  (download)");
                            feedback.play(audio::Cue::open, 0.9f);
                            break;
                        }
                    }
                    if (item.mirrors.size() > 1) // v8.39: time the mirrors, start on the fastest
                    {''')
# file manager: Square copies a share file to the console
s = rep(s, '''            if (is_smb(files_cwd_) && (input.is_pressed(Action::west) || input.is_pressed(Action::north) ||''', '''            if (is_smb(files_cwd_) && input.is_pressed(Action::west) && files_sel_ >= 0 && // v8.70: copy to the console
                files_sel_ < static_cast<int>(entries_.size()) && !entries_[static_cast<std::size_t>(files_sel_)].is_dir)
            {
                const FsEntry &ce = entries_[static_cast<std::size_t>(files_sel_)];
                const std::string full = files_cwd_ + "/" + ce.name;
                std::string url = "http://127.0.0.1:2124/smb?url=" + url_enc(full);
                if (is_sftp(full)) url = "http://127.0.0.1:2124/sftp?url=" + url_enc(full);
                if (is_nfs(full)) { const std::string root = nfs_root_of(full); url = "http://127.0.0.1:2124/nfs?root=" + url_enc(root) + "&path=" + url_enc(full.substr(root.size())); }
                if (is_ftp(full)) { char fu[3600]; pp_ftp_url_escape(full.c_str(), fu, sizeof(fu)); url = fu; }
                const int rc = start_download(ce.name, url, psplay::Downloader::kDir());
                fm_flash_ = rc >= 0 ? std::string(T("Copying to the console: ", "Copia sulla console: ")) + ce.name + T("  \\xC2\\xB7  see Downloads", "  \\xC2\\xB7  vedi Download")
                                    : std::string(T("Could not start the copy of ", "Impossibile avviare la copia di ")) + ce.name;
                PPL_I("fm", "copy from share %s -> %s: rc %d", psplay::redact_url(full).c_str(), psplay::Downloader::kDir(), rc);
                feedback.play(rc >= 0 ? audio::Cue::select : audio::Cue::error, 0.85f);
                return;
            }
            if (is_smb(files_cwd_) && (input.is_pressed(Action::west) || input.is_pressed(Action::north) ||''')
s = rep(s, '''                fm_flash_ = T("PC shares are read-only here: open videos and music with X",
                              "Le condivisioni PC qui sono in sola lettura: apri video e musica con X");''', '''                fm_flash_ = T("PC shares: X plays videos and music, Square copies the file to the console",
                              "Condivisioni PC: X riproduce video e musica, Quadrato copia il file sulla console"); // v8.70''')
save('src/concepts/psplay.cpp', s)
print('patch_v870_a_downloads: ok')
