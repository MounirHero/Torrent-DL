# v8.71 (a): copy from the console to a PC share (the other half of "copy between server and console").
#  - pp_smb_put / pp_nfs_put / pp_sftp_put / pp_ftp_put write a local file to the share, reporting the bytes sent.
#    Signatures checked against the bundled headers (libnfs nfs_write takes count before buf here).
#  - File manager: copy files on the console as usual (Square, or several marked with L1), open a PC share and press
#    Options to paste them there. A worker sends them one by one with name and percentage; the folder reloads at the end.
#    Folders are skipped (files only for now).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
def add_decl(h, decl):
    s = load(h)
    i = s.rindex('#ifdef __cplusplus\n}') if '#ifdef __cplusplus\n}' in s else s.rindex('#endif')
    save(h, s[:i] + decl + '\n' + s[i:])
add_decl('src/ppcore/pp_smb.h', 'int pp_smb_put(const char *url, const char *local, volatile long long *done); /* v8.71: write a file */')
add_decl('src/ppcore/pp_nfs.h', 'int pp_nfs_put(const char *root, const char *rel, const char *local, volatile long long *done); /* v8.71 */')
add_decl('src/ppcore/pp_sftp.h', 'int pp_sftp_put(const char *url, const char *local, volatile long long *done); /* v8.71 */')
add_decl('src/ppcore/pp_ftp.h', 'int pp_ftp_put(const char *url, const char *local, volatile long long *done); /* v8.71 */')
save('src/ppcore/pp_smb.c', load('src/ppcore/pp_smb.c') + r'''
/* v8.71: write a local file to the share (created or replaced) */
int pp_smb_put(const char *url, const char *local, volatile long long *done)
{
    FILE *in = fopen(local, "rb");
    if (!in) return -1;
    conn_t c; char err[256];
    if (smb_connect(url, &c, err, sizeof(err)) < 0) { smb_close(&c); fclose(in); return -2; }
    struct smb2fh *fh = smb2_open(c.ctx, c.u->path ? c.u->path : "", O_WRONLY | O_CREAT | O_TRUNC);
    if (!fh) { smb_close(&c); fclose(in); return -3; }
    uint8_t *buf = (uint8_t *)malloc(65536);
    int ok = buf ? 0 : -4;
    uint64_t pos = 0;
    size_t n;
    while (buf && (n = fread(buf, 1, 65536, in)) > 0)
    {
        size_t off = 0;
        while (off < n)
        {
            int w = smb2_pwrite(c.ctx, fh, buf + off, (uint32_t)(n - off), pos);
            if (w <= 0) { ok = -5; break; }
            off += (size_t)w; pos += (uint64_t)w;
            if (done) *done = (long long)pos;
        }
        if (ok) break;
    }
    free(buf);
    smb2_close(c.ctx, fh);
    smb_close(&c);
    fclose(in);
    return ok;
}
''')
save('src/ppcore/pp_nfs.c', load('src/ppcore/pp_nfs.c') + r'''
/* v8.71: write a local file to the export (created or replaced). nfs_write(nfs, fh, count, buf) in this libnfs */
int pp_nfs_put(const char *root, const char *rel, const char *local, volatile long long *done)
{
    FILE *in = fopen(local, "rb");
    if (!in) return -1;
    char err[256];
    struct nfs_context *n = nfs_connect(root, err, sizeof(err));
    if (!n) { fclose(in); return -2; }
    struct nfsfh *fh = NULL;
    if (nfs_creat(n, rel_or_root(rel), 0644, &fh) != 0) { nfs_done(n); fclose(in); return -3; }
    char *buf = (char *)malloc(65536);
    int ok = buf ? 0 : -4;
    long long pos = 0;
    size_t got;
    while (buf && (got = fread(buf, 1, 65536, in)) > 0)
    {
        size_t off = 0;
        while (off < got)
        {
            int w = nfs_write(n, fh, (uint64_t)(got - off), buf + off);
            if (w <= 0) { ok = -5; break; }
            off += (size_t)w; pos += w;
            if (done) *done = pos;
        }
        if (ok) break;
    }
    free(buf);
    nfs_close(n, fh);
    nfs_done(n);
    fclose(in);
    return ok;
}
''')
save('src/ppcore/pp_sftp.c', load('src/ppcore/pp_sftp.c') + r'''
/* v8.71: write a local file over SFTP (created or replaced, mode 0644) */
int pp_sftp_put(const char *url, const char *local, volatile long long *done)
{
    FILE *in = fopen(local, "rb");
    if (!in) return -1;
    conn_t c; char err[256];
    if (sftp_open_conn(url, &c, err, sizeof(err)) < 0) { sftp_close_all(&c); fclose(in); return -2; }
    LIBSSH2_SFTP_HANDLE *h = libssh2_sftp_open_ex(c.f, c.path, (unsigned)strlen(c.path),
                                                  LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC, 0644, LIBSSH2_SFTP_OPENFILE);
    if (!h) { sftp_close_all(&c); fclose(in); return -3; }
    char *buf = (char *)malloc(65536);
    int ok = buf ? 0 : -4;
    long long pos = 0;
    size_t n;
    while (buf && (n = fread(buf, 1, 65536, in)) > 0)
    {
        size_t off = 0;
        while (off < n)
        {
            ssize_t w = libssh2_sftp_write(h, buf + off, n - off);
            if (w <= 0) { ok = -5; break; }
            off += (size_t)w; pos += w;
            if (done) *done = pos;
        }
        if (ok) break;
    }
    free(buf);
    libssh2_sftp_close_handle(h);
    sftp_close_all(&c);
    fclose(in);
    return ok;
}
''')
save('src/ppcore/pp_ftp.c', load('src/ppcore/pp_ftp.c') + r'''
/* v8.71: upload a local file over FTP (url = escaped ftp:// URL of the target file) */
struct put_ctx { FILE *in; volatile long long *done; long long sent; };
static size_t on_read(char *buf, size_t sz, size_t nm, void *ud)
{
    struct put_ctx *p = (struct put_ctx *)ud;
    size_t r = fread(buf, 1, sz * nm, p->in);
    p->sent += (long long)r;
    if (p->done) *p->done = p->sent;
    return r;
}
int pp_ftp_put(const char *url, const char *local, volatile long long *done)
{
    FILE *in = fopen(local, "rb");
    if (!in) return -1;
    fseek(in, 0, SEEK_END);
    const long long size = ftell(in);
    fseek(in, 0, SEEK_SET);
    CURL *c = curl_easy_init();
    if (!c) { fclose(in); return -2; }
    struct put_ctx p = {in, done, 0};
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_UPLOAD, 1L);
    curl_easy_setopt(c, CURLOPT_READFUNCTION, on_read);
    curl_easy_setopt(c, CURLOPT_READDATA, &p);
    curl_easy_setopt(c, CURLOPT_INFILESIZE_LARGE, (curl_off_t)size);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);   /* give up only if nothing moves for 30 s */
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_cleanup(c);
    fclose(in);
    return rc == CURLE_OK ? 0 : -10 - (int)rc;
}
''')
s = load('src/concepts/psplay.cpp')
s = rep(s, '''            if (is_smb(files_cwd_) && input.is_pressed(Action::west) && files_sel_ >= 0 && // v8.70: copy to the console''', '''            if (is_smb(files_cwd_) && input.is_pressed(Action::menu)) // v8.71: paste the copied console files onto the PC
            {
                if (up_state_.load() == 1) { fm_flash_ = T("A copy to the PC is already running", "Una copia verso il PC e' gia' in corso"); return; }
                std::vector<std::string> srcs;
                for (const std::string &p : fm_sources()) if (!is_smb(p)) srcs.push_back(p);
                if (srcs.empty()) { fm_flash_ = T("Copy files on the console first (Square), then press Options here", "Prima copia dei file sulla console (Quadrato), poi premi Options qui"); return; }
                up_state_.store(1);
                up_done_ = 0;
                if (!psplay::spawn_worker("fm_upload", &PsPlay::up_worker, new UpJob{this, srcs, files_cwd_}))
                    up_state_.store(0);
                feedback.play(audio::Cue::select, 0.85f);
                return;
            }
            if (is_smb(files_cwd_) && input.is_pressed(Action::west) && files_sel_ >= 0 && // v8.70: copy to the console''')
s = rep(s, '''        if (netform_open_) { netform_update(input, feedback); return; } // v8.51: network-folder form''', '''        if (netform_open_) { netform_update(input, feedback); return; } // v8.51: network-folder form
        up_tick(); // v8.71: progress and result of a copy to the PC''')
s = rep(s, '''                fm_flash_ = T("PC shares: X plays videos and music, Square copies the file to the console",
                              "Condivisioni PC: X riproduce video e musica, Quadrato copia il file sulla console"); // v8.70''', '''                fm_flash_ = T("PC shares: X plays, Square copies the file to the console, Options pastes your console files here",
                              "Condivisioni PC: X riproduce, Quadrato copia il file sulla console, Options incolla qui i file della console"); // v8.71''')
impl = r'''    // ================= v8.71: copy from the console to a PC share =================
    struct UpJob { PsPlay *self; std::vector<std::string> srcs; std::string dir; };
    std::atomic<int> up_state_{0}; // 0 idle, 1 running, 2 finished (result waiting)
    volatile long long up_done_ = 0;
    long long up_total_ = 0;
    std::mutex up_mx_;
    std::string up_name_, up_result_;
    static void *up_worker(void *arg)
    {
        std::unique_ptr<UpJob> job(static_cast<UpJob *>(arg));
        PsPlay *self = job->self;
        int ok = 0, bad = 0, dirs = 0;
        for (const std::string &src : job->srcs)
        {
            struct stat st {};
            if (::stat(src.c_str(), &st) != 0) { ++bad; continue; }
            if (S_ISDIR(st.st_mode)) { ++dirs; continue; }
            const std::string name = src.substr(src.find_last_of('/') + 1);
            const std::string target = job->dir + "/" + name;
            { std::lock_guard<std::mutex> lk(self->up_mx_); self->up_name_ = name; self->up_total_ = static_cast<long long>(st.st_size); }
            self->up_done_ = 0;
            int rc;
            if (self->is_sftp(target)) rc = pp_sftp_put(target.c_str(), src.c_str(), &self->up_done_);
            else if (self->is_nfs(target)) { const std::string root = self->nfs_root_of(target); rc = pp_nfs_put(root.c_str(), target.substr(root.size()).c_str(), src.c_str(), &self->up_done_); }
            else if (self->is_ftp(target)) { char fu[3600]; pp_ftp_url_escape(target.c_str(), fu, sizeof(fu)); rc = pp_ftp_put(fu, src.c_str(), &self->up_done_); }
            else rc = pp_smb_put(target.c_str(), src.c_str(), &self->up_done_);
            PPL_I("fm", "copy to PC %s -> %s: rc %d", src.c_str(), psplay::redact_url(target).c_str(), rc);
            if (rc == 0) ++ok; else ++bad;
        }
        std::string r = std::to_string(ok) + self->T(" file(s) copied to the PC", " file copiati sul PC");
        if (bad) r += "  \xC2\xB7  " + std::to_string(bad) + self->T(" failed (see the log)", " non riusciti (vedi il log)");
        if (dirs) r += "  \xC2\xB7  " + std::to_string(dirs) + self->T(" folder(s) skipped: files only for now", " cartelle saltate: per ora solo file");
        { std::lock_guard<std::mutex> lk(self->up_mx_); self->up_result_ = r; }
        self->up_state_.store(2);
        return nullptr;
    }
    void up_tick()
    {
        const int st = up_state_.load();
        if (st == 1)
        {
            std::lock_guard<std::mutex> lk(up_mx_);
            const int pct = up_total_ > 0 ? static_cast<int>(100 * up_done_ / up_total_) : 0;
            fm_flash_ = std::string(T("Copying to the PC: ", "Copia sul PC: ")) + up_name_ + "  " + std::to_string(std::clamp(pct, 0, 100)) + "%";
        }
        else if (st == 2)
        {
            { std::lock_guard<std::mutex> lk(up_mx_); fm_flash_ = up_result_; }
            up_state_.store(0);
            if (is_smb(files_cwd_)) smb_load_dir(); // the new files show up
        }
    }
'''
s = rep(s, '    // ================= v8.69: installed game version and trophy probe =================', impl + '    // ================= v8.69: installed game version and trophy probe =================')
save('src/concepts/psplay.cpp', s)
print('patch_v871_a_upload: ok')
