# v8.92 (a): two-pane file manager - icons, and copy / move between the panes to and from network folders.
#  The two panes (v8.41) copied only between console paths. Now:
#  - console -> network folder (FTP, SMB, SFTP, NFS) in the other pane: the PC copy worker (up_worker) writes there; a move
#    deletes the console file only after its copy succeeded;
#  - network folder -> console: FTP with pp_ftp_get straight into the other pane's folder (several files one after the
#    other), SMB/SFTP/NFS through the downloader (the local proxy) into that folder; a move copies (no safe remote delete
#    here) and says so; folders are skipped (files only, as for the single pane);
#  - between two network folders: not done, with a clear note.
#  - Each row has the file manager's icon (draw_fm_icon at 72 %, the rows are 36 px).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''                if (e.is_dir) list.rounded_rect({tx, y + 11, 14, 12}, 3, page_accent_.with_alpha(0.85f));
                else list.rounded_rect({tx + 2, y + 9, 10, 15}, 2, kWhite.with_alpha(0.35f));
                tx += 26;''', '''                list.push_transform(0.72f, tx + 14, y + 17, 0, 0); // v8.92: the file manager's icons, scaled to the 36 px rows
                draw_fm_icon(list, fonts, fm_type(e.name, e.is_dir), e.name, tx + 14, y + 17);
                list.pop_transform();
                tx += 36;''')
s = rep(s, '''        std::vector<std::string> srcs(fm_marks_.begin(), fm_marks_.end());
        if (srcs.empty() && files_sel_ >= 0 && files_sel_ < static_cast<int>(entries_.size()))
            srcs.push_back(fm_full(entries_[static_cast<std::size_t>(files_sel_)]));
        int queued = 0, refused = 0;''', '''        if (is_smb(files_cwd_) || is_smb(fm2_cwd_)) { fm_transfer_net(move, feedback); return; } // v8.92: network folders
        std::vector<std::string> srcs(fm_marks_.begin(), fm_marks_.end());
        if (srcs.empty() && files_sel_ >= 0 && files_sel_ < static_cast<int>(entries_.size()))
            srcs.push_back(fm_full(entries_[static_cast<std::size_t>(files_sel_)]));
        int queued = 0, refused = 0;''')
s = rep(s, '''    struct UpJob { PsPlay *self; std::vector<std::string> srcs; std::string dir; };''',
           '''    struct UpJob { PsPlay *self; std::vector<std::string> srcs; std::string dir; bool move = false; }; // v8.92: move''')
s = rep(s, '''            PPL_I("fm", "copy to PC %s -> %s: rc %d", src.c_str(), psplay::redact_url(target).c_str(), rc);
            if (rc == 0) ++ok; else ++bad;''', '''            PPL_I("fm", "copy to PC %s -> %s: rc %d", src.c_str(), psplay::redact_url(target).c_str(), rc);
            if (rc == 0 && job->move) // v8.92: a move removes the console file only after a good copy
            {
                const bool gone = ::remove(src.c_str()) == 0;
                PPL_I("fm", "move to PC: %s %s", src.c_str(), gone ? "removed" : "kept (could not remove)");
            }
            if (rc == 0) ++ok; else ++bad;''')
impl = r'''    // ================= v8.92: two panes with network folders =================
    void fm_transfer_net(bool move, app::Feedback &feedback)
    {
        const bool src_net = is_smb(files_cwd_), dst_net = is_smb(fm2_cwd_);
        if (src_net && dst_net)
        {
            fm_flash_ = T("Between two network folders: copy to the console first", "Tra due cartelle di rete: copia prima sulla console");
            feedback.play(audio::Cue::error, 0.7f);
            return;
        }
        if (up_state_.load() == 1) { fm_flash_ = T("A copy is already running", "Una copia e' gia' in corso"); return; }
        std::vector<std::string> srcs(fm_marks_.begin(), fm_marks_.end());
        if (srcs.empty() && files_sel_ >= 0 && files_sel_ < static_cast<int>(entries_.size()))
            srcs.push_back(fm_full(entries_[static_cast<std::size_t>(files_sel_)]));
        fm_marks_.clear();
        if (srcs.empty()) return;
        if (dst_net) // console -> PC
        {
            up_state_.store(1);
            up_dir_ = 0;
            up_done_ = 0;
            auto *job = new UpJob{this, srcs, fm2_cwd_};
            job->move = move;
            if (!psplay::spawn_worker("fm_upload", &PsPlay::up_worker, job)) { up_state_.store(0); fm_flash_ = T("Could not start the copy", "Impossibile avviare la copia"); return; }
            fm_flash_ = std::string(move ? T("Moving to the PC: ", "Sposto sul PC: ") : T("Copying to the PC: ", "Copia sul PC: ")) + std::to_string(srcs.size()) + T(" item(s)", " elementi");
            PPL_I("fm", "dual %s to the network: %zu item(s) -> %s", move ? "move" : "copy", srcs.size(), psplay::redact_url(fm2_cwd_).c_str());
            feedback.play(audio::Cue::open, 0.85f);
            return;
        }
        // PC -> console: files only, into the other pane's folder
        std::set<std::string> dirs_here;
        for (const FsEntry &e : entries_) if (e.is_dir) dirs_here.insert(fm_full(e));
        std::vector<std::string> ftp;
        int queued = 0, dirs = 0;
        for (const std::string &src : srcs)
        {
            if (dirs_here.count(src)) { ++dirs; continue; }
            const std::string name = src.substr(src.find_last_of('/') + 1);
            if (is_ftp(src)) { ftp.push_back(src); continue; }
            std::string url = "http://127.0.0.1:2124/smb?url=" + url_enc(src);
            if (is_sftp(src)) url = "http://127.0.0.1:2124/sftp?url=" + url_enc(src);
            if (is_nfs(src)) { const std::string root = nfs_root_of(src); url = "http://127.0.0.1:2124/nfs?root=" + url_enc(root) + "&path=" + url_enc(src.substr(root.size())); }
            if (start_download(name, url, fm2_cwd_) >= 0) ++queued;
        }
        if (!ftp.empty()) // FTP files one after the other, straight into the folder
        {
            up_state_.store(1);
            up_dir_ = 1;
            up_done_ = 0;
            const std::string dir = fm2_cwd_;
            std::thread([this, ftp, dir] {
                psplay::log::thread_enter("fm_ftp_get");
                int ok = 0, bad = 0;
                for (const std::string &src : ftp)
                {
                    char fu[3600];
                    pp_ftp_url_escape(src.c_str(), fu, sizeof(fu));
                    const std::string name = src.substr(src.find_last_of('/') + 1), dest = dir + "/" + name;
                    { std::lock_guard<std::mutex> lk(up_mx_); up_name_ = name; up_total_ = 0; }
                    up_done_ = 0;
                    const int rc = pp_ftp_get(fu, dest.c_str(), &up_done_);
                    PPL_I("fm", "dual FTP copy %s -> %s: rc %d", name.c_str(), dest.c_str(), rc);
                    if (rc == 0) ++ok; else ++bad;
                }
                { std::lock_guard<std::mutex> lk(up_mx_); up_result_ = std::to_string(ok) + T(" file(s) copied to the console", " file copiati sulla console") +
                                                                    (bad ? "  \xC2\xB7  " + std::to_string(bad) + T(" failed (see the log)", " non riusciti (vedi il log)") : std::string()); }
                up_state_.store(2);
            }).detach();
        }
        fm_flash_ = std::string(T("Copying to the console: ", "Copia sulla console: ")) + std::to_string(queued + static_cast<int>(ftp.size())) + T(" item(s)", " elementi") +
                    (queued ? std::string(T("  \xC2\xB7  see Downloads", "  \xC2\xB7  vedi Download")) : std::string());
        if (move) fm_flash_ += T("  \xC2\xB7  from a network folder the original stays", "  \xC2\xB7  da una cartella di rete l'originale resta");
        if (dirs) fm_flash_ += std::string("  \xC2\xB7  ") + std::to_string(dirs) + T(" folder(s) skipped: files only for now", " cartelle saltate: per ora solo file");
        PPL_I("fm", "dual copy from the network: %d via downloads, %zu via FTP, %d folder(s) skipped -> %s", queued, ftp.size(), dirs, fm2_cwd_.c_str());
        feedback.play(audio::Cue::open, 0.85f);
    }
'''
s = rep(s, '    // ================= v8.88: storage and "on now" in the hero =================', impl + '    // ================= v8.88: storage and "on now" in the hero =================')
save('src/concepts/psplay.cpp', s)
print('patch_v892_a_fm: ok')
