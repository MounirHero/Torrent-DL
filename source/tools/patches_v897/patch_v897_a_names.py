# v8.97 (a): files keep their original names (user: uploads, copies and moves renamed files).
#  Web panel / server:
#  - wui_sanitize_name removed every ".." inside a name ("Film..2024.mkv" -> "Film2024.mkv"), stripped a leading dot and
#    turned ":" into "_". Now only "/", "\" and control characters change; only the names "." and ".." are refused;
#    ":*?"<>|" are changed only on USB drives (exFAT/FAT cannot hold them).
#  - Uploads: the panel sends X-Filename percent-encoded with "X-Filename-Encoding: uri" (a raw header turned accented
#    names into broken bytes and made names outside Latin-1 fail); the server decodes it (old clients unchanged).
#  - /api/fs/op refused any path containing ".." (also inside a name); now only a ".." path component is refused.
#    rename and paste no longer overwrite silently: an existing target answers 409 unless mode=replace (or mode=keep for
#    paste: "name (2).ext"); the panel asks before replacing on rename.
#  App file manager:
#  - Paste and copy/move to the other pane renamed silently ("_copy") when the name existed: now a dialog asks Skip /
#    Keep both ("name (2).ext", the default) / Replace (destructive button; the old one is removed by the job thread).
#    A copy into the same folder still gets a numbered name without asking.
#  - Folder copies skipped hidden files (names starting with "."): now everything is copied.
import io, os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
# ---------------- server
c = load('src/ppcore/pp_webui.c')
c = rep(c, '''static void wui_sanitize_name(char *fn)
{
    for (char *p = fn; *p; p++)
        if (*p == '/' || *p == '\\\\' || *p == ':' || (unsigned char)*p < 0x20)
            *p = '_';
    char *d;
    while ((d = strstr(fn, "..")) != NULL)
        memmove(d, d + 2, strlen(d + 2) + 1);
    while (fn[0] == ' ' || fn[0] == '.')
        memmove(fn, fn + 1, strlen(fn));
    if (!fn[0])
        snprintf(fn, 256, "upload-%lld.bin", (long long)time(NULL));
}''', '''static void wui_sanitize_name(char *fn) /* v8.97: keeps the original name - only what a name cannot hold changes */
{
    for (char *p = fn; *p; p++)
        if (*p == '/' || *p == '\\\\' || (unsigned char)*p < 0x20)
            *p = '_';
    while (fn[0] == ' ')
        memmove(fn, fn + 1, strlen(fn));
    if (!fn[0] || !strcmp(fn, ".") || !strcmp(fn, ".."))
        snprintf(fn, 256, "upload-%lld.bin", (long long)time(NULL));
}
/* v8.97: USB drives (exFAT/FAT) cannot hold these characters */
static void wui_fat_name(char *fn)
{
    for (char *p = fn; *p; p++)
        if (strchr(":*?\\"<>|", *p)) *p = '_';
}
/* v8.97: the panel sends X-Filename percent-encoded (any language, any symbol) with X-Filename-Encoding: uri */
static void wui_filename_decode(const char *req, char *fn, int cap)
{
    char enc[16] = {0};
    if (find_header(req, "x-filename-encoding", enc, sizeof(enc)) && !strncasecmp(enc, "uri", 3))
    {
        char raw[512];
        snprintf(raw, sizeof raw, "%s", fn);
        url_decode(raw, fn, cap);
    }
}
/* v8.97: only a ".." path component is refused (a ".." inside a name is fine) */
static int wui_has_dotdot(const char *p)
{
    for (const char *s = p; *s;)
    {
        const char *e = strchr(s, '/');
        const size_t l = e ? (size_t)(e - s) : strlen(s);
        if (l == 2 && s[0] == '.' && s[1] == '.') return 1;
        if (!e) break;
        s = e + 1;
    }
    return 0;
}
/* v8.97: "dir/base (2).ext" - the first free name */
static void wui_unique(const char *dir, const char *name, char *out, size_t cap)
{
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) dot = name + strlen(name);
    for (int k = 2; k < 1000; k++)
    {
        snprintf(out, cap, "%s/%.*s (%d)%s", dir, (int)(dot - name), name, k, dot);
        if (access(out, F_OK) != 0) return;
    }
}''')
c = rep(c, '''    if (!fn_buf[0])
        snprintf(fn_buf, sizeof(fn_buf), "upload-%lld.bin",
                 (long long)time(NULL));
    wui_sanitize_name(fn_buf);''', '''    else
        wui_filename_decode(req, fn_buf, sizeof(fn_buf)); /* v8.97 */
    if (!fn_buf[0])
        snprintf(fn_buf, sizeof(fn_buf), "upload-%lld.bin",
                 (long long)time(NULL));
    wui_sanitize_name(fn_buf);
    if (dest_dir[0] == '/' && !strncmp(dest_dir, "/mnt/usb", 8)) wui_fat_name(fn_buf); /* v8.97 */''')
c = rep(c, '''static void handle_upload_chunk(int fd, char *req, ssize_t n, const char *dest_dir)''', '''static void wui_sanitize_name(char *fn); /* v8.97: defined below */
static void wui_filename_decode(const char *req, char *fn, int cap);
static void handle_upload_chunk(int fd, char *req, ssize_t n, const char *dest_dir)''')
c = rep(c, '''    char filename[256];
    snprintf(filename, sizeof(filename), "%s", fn_buf);''', '''    wui_filename_decode(req, fn_buf, sizeof(fn_buf)); /* v8.97 */
    wui_sanitize_name(fn_buf);
    char filename[256];
    snprintf(filename, sizeof(filename), "%s", fn_buf);''')
c = rep(c, '''        char op[16]={0}, src[600]={0}, dst[600]={0};
        query_param(body, "op", op, sizeof(op));
        query_param(body, "src", src, sizeof(src));
        query_param(body, "dst", dst, sizeof(dst));
        if (strstr(src, "..") || strstr(dst, "..")) {''', '''        char op[16]={0}, src[600]={0}, dst[600]={0}, mode[16]={0};
        query_param(body, "op", op, sizeof(op));
        query_param(body, "src", src, sizeof(src));
        query_param(body, "dst", dst, sizeof(dst));
        query_param(body, "mode", mode, sizeof(mode)); /* v8.97: "" ask (409), "replace", "keep" (paste: a numbered name) */
        if (wui_has_dotdot(src) || wui_has_dotdot(dst)) {''')
c = rep(c, '''        else if (!strcmp(op, "rename") && src[0] && dst[0]) rc = rename(src, dst);''', '''        else if (!strcmp(op, "rename") && src[0] && dst[0]) {
            if (strcasecmp(src, dst) != 0 && access(dst, F_OK) == 0) { /* v8.97: never overwrite silently */
                if (strcmp(mode, "replace") != 0) { reply(fd, "409 Conflict", "text/plain", "exists\\n"); goto cleanup; }
                pp_rm_rf(dst);
            }
            rc = rename(src, dst);
        }''')
c = rep(c, '''            char full[1200];
            snprintf(full, sizeof(full), "%s/%s", dst, bn);
            rc = s_clip_cut ? rename(s_clip, full) : pp_cp_recursive(s_clip, full);''', '''            char full[1200];
            snprintf(full, sizeof(full), "%s/%s", dst, bn);
            if (access(full, F_OK) == 0 && strcmp(full, s_clip) != 0) { /* v8.97: never overwrite silently */
                if (!strcmp(mode, "keep")) wui_unique(dst, bn, full, sizeof(full));
                else if (!strcmp(mode, "replace")) pp_rm_rf(full);
                else { reply(fd, "409 Conflict", "text/plain", "exists\\n"); goto cleanup; }
            }
            rc = s_clip_cut ? rename(s_clip, full) : pp_cp_recursive(s_clip, full);''')
save('src/ppcore/pp_webui.c', c)
# ---------------- panel
j = load('webui/app.js')
j = rep(j, '''x.open('POST', '/upload/fs?dir=' + enc(FS.path), true); x.setRequestHeader('X-Filename', f.name);''',
           '''x.open('POST', '/upload/fs?dir=' + enc(FS.path), true); x.setRequestHeader('X-Filename', encodeURIComponent(f.name)); x.setRequestHeader('X-Filename-Encoding', 'uri'); // v8.97: the original name, any language''')
j = rep(j, '''      if (a.dataset.a === 'ren') { const nn = prompt('New name', n); if (nn && nn !== n) jpost('/api/fs/op', {op: 'rename', src: p, dst: p.replace(/[^/]*$/, '') + nn}).then(() => { sheetClose(); this.load(); }); }''',
           '''      if (a.dataset.a === 'ren') { const nn = prompt('New name', n); if (nn && nn !== n) { // v8.97: ask before replacing an existing file
        const dst = p.replace(/[^/]*$/, '') + nn;
        const go = mode => fetch('/api/fs/op', {method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'}, body: 'op=rename&src=' + enc(p) + '&dst=' + enc(dst) + (mode ? '&mode=' + mode : '')}).then(need_login);
        go('').then(r => r.status === 409 ? (confirm('"' + nn + '" already exists here. Replace it?') ? go('replace') : null) : r)
          .then(r => { if (r && !r.ok) toast('Rename failed', 'err'); sheetClose(); this.load(); }).catch(() => toast('Rename failed', 'err'));
      } }''')
save('webui/app.js', j)
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
# ---------------- jobs: replace + hidden files
jb = load('src/psplay/jobs.hpp')
jb = rep(jb, '''            if (de->d_name[0] == '.')
                continue;
            if (!copy_recursive(from + "/" + de->d_name, to + "/" + de->d_name))''', '''            if (!std::strcmp(de->d_name, ".") || !std::strcmp(de->d_name, "..")) // v8.97: hidden files are copied too
                continue;
            if (!copy_recursive(from + "/" + de->d_name, to + "/" + de->d_name))''')
jb = rep(jb, '''            else if (j.kind == Job::copy)
            {
                ok = copy_recursive(j.src, j.dst);''', '''            else if (j.kind == Job::copy)
            {
                if (j.replace && j.dst != j.src) remove_recursive(j.dst); // v8.97: the user chose Replace
                ok = copy_recursive(j.src, j.dst);''')
jb = rep(jb, '''                // v7.9: stesso filesystem -> rename istantaneo; altrimenti copia e poi''', '''                if (j.replace && j.dst != j.src) remove_recursive(j.dst); // v8.97: the user chose Replace
                // v7.9: stesso filesystem -> rename istantaneo; altrimenti copia e poi''')
save('src/psplay/jobs.hpp', jb)
print('patch_v897_a_names (server, panel, jobs): ok')
# ---------------- jobs: the replace flag
jb = load('src/psplay/jobs.hpp')
jb = rep(jb, '''    std::string label;''', '''    std::string label;
    bool replace = false; // v8.97: remove an existing destination first (the user chose Replace)''')
jb = rep(jb, '''    int add(Job::Kind kind, const std::string &src, const std::string &dst,
            const std::string &label)
    {
        Job j;
        j.kind = kind;
        j.src = src;
        j.dst = dst;
        j.label = label;''', '''    int add(Job::Kind kind, const std::string &src, const std::string &dst,
            const std::string &label, bool replace = false)
    {
        Job j;
        j.kind = kind;
        j.src = src;
        j.dst = dst;
        j.label = label;
        j.replace = replace;''')
save('src/psplay/jobs.hpp', jb)
# ---------------- app file manager: ask on name conflicts
s = load('src/concepts/psplay.cpp')
a = s.index('    void fm_paste(app::Feedback &feedback)\n    {')
b = s.index('    void fm_prompt_done(app::Feedback &feedback)', a)
s = s[:a] + r'''    // ================= v8.97: name conflicts - ask instead of renaming silently =================
    struct FmPend { std::string src, dest, name; bool conflict = false; };
    std::vector<FmPend> fm_pend_;
    bool fm_pend_move_ = false, fm_pend_clip_ = false;
    int fm_pend_refused_ = 0;
    int fm_dlg_kind_ = 0; // fm_dialog_: 0 delete, 1 name conflict
    static std::string fm_unique(const std::string &dir, const std::string &name) // "dir/base (2).ext", the first free one
    {
        const std::size_t dot = name.rfind('.');
        const std::string base = dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
        const std::string ext = dot == std::string::npos || dot == 0 ? "" : name.substr(dot);
        for (int k = 2; k < 1000; ++k)
        {
            const std::string d = dir + "/" + base + " (" + std::to_string(k) + ")" + ext;
            if (::access(d.c_str(), F_OK) != 0) return d;
        }
        return dir + "/" + base + " (" + std::to_string(static_cast<long>(std::time(nullptr))) + ")" + ext;
    }
    // mode: 0 skip the existing ones, 1 keep both (a numbered name), 2 replace
    void fm_pend_run(int mode, app::Feedback &feedback)
    {
        int queued = 0, skipped = 0, renamed = 0, replaced = 0;
        for (const FmPend &p : fm_pend_)
        {
            std::string dest = p.dest;
            bool replace = false;
            if (p.conflict)
            {
                if (mode == 0) { ++skipped; continue; }
                if (mode == 1) { dest = fm_unique(dest.substr(0, dest.rfind('/')), p.name); ++renamed; }
                else { replace = true; ++replaced; }
            }
            jobs_.add(fm_pend_move_ ? psplay::Job::move : psplay::Job::copy, p.src, dest, std::string(fm_pend_move_ ? "Move " : "Copy ") + p.name, replace);
            ++queued;
        }
        PPL_I("fm", "%s: %d queued (%d with a new name, %d replacing), %d skipped, %d refused", fm_pend_move_ ? "move" : "copy",
              queued, renamed, replaced, skipped, fm_pend_refused_);
        fm_flash_ = std::string(fm_pend_move_ ? T("Moving", "Spostamento") : T("Copying", "Copia")) + T(" in the background: ", " in sottofondo: ") +
                    std::to_string(queued) + T(" item(s)", " elementi");
        if (skipped > 0) fm_flash_ += std::string("  \xC2\xB7  ") + std::to_string(skipped) + T(" skipped (already there)", " saltati (gia' presenti)");
        if (fm_pend_refused_ > 0)
            fm_flash_ += std::string(" (") + std::to_string(fm_pend_refused_) + T(" refused: folder inside itself)", " rifiutati: cartella dentro se stessa)");
        if (fm_pend_move_ && fm_pend_clip_) { fm_clip_.clear(); fm_cut_ = false; }
        fm_pend_.clear();
        fm_built_gen_ = -1;
        feedback.play(queued > 0 ? audio::Cue::open : audio::Cue::error, 0.9f);
    }
    void fm_pend_ask(app::Feedback &feedback)
    {
        int n = 0;
        std::string first;
        for (const FmPend &p : fm_pend_)
            if (p.conflict) { if (!n) first = p.name; ++n; }
        if (n == 0) { fm_pend_run(1, feedback); return; }
        ui::DialogContent c;
        c.icon = ui::StatusKind::question;
        c.title = n == 1 ? std::string("\"") + first + "\" " + T("is already here", "e' gia' qui") : std::to_string(n) + T(" items are already here", " elementi sono gia' qui");
        c.body = T("Keep both (the new ones get a number), replace the ones already here, or skip them.",
                   "Tieni entrambi (i nuovi prendono un numero), sostituisci quelli gia' presenti o saltali.");
        c.buttons = {{T("Skip", "Salta")}, {T("Keep both", "Tieni entrambi"), ui::ButtonKind::primary}, {T("Replace", "Sostituisci"), ui::ButtonKind::secondary, true}};
        c.default_button = 1;
        fm_dlg_kind_ = 1;
        fm_dialog_.open(std::move(c), feedback);
    }
    void fm_paste(app::Feedback &feedback)
    {
        const std::vector<std::string> srcs = fm_sources();
        if (srcs.empty() || files_cwd_.empty())
            return;
        fm_pend_.clear();
        fm_pend_move_ = fm_cut_;
        fm_pend_clip_ = fm_cut_;
        fm_pend_refused_ = 0;
        for (const std::string &src : srcs)
        {
            const std::size_t slash = src.rfind('/');
            const std::string name = slash == std::string::npos ? src : src.substr(slash + 1);
            if (files_cwd_ == src || files_cwd_.rfind(src + "/", 0) == 0) { ++fm_pend_refused_; continue; } // a folder into itself
            FmPend p{src, files_cwd_ + "/" + name, name, false};
            if (p.dest == src) { if (fm_cut_) continue; p.dest = fm_unique(files_cwd_, name); } // a copy in the same folder
            else p.conflict = ::access(p.dest.c_str(), F_OK) == 0;
            fm_pend_.push_back(std::move(p));
        }
        fm_marks_.clear();
        fm_pend_ask(feedback);
    }

''' + s[b:]
a = s.index('    void fm_transfer(bool move, app::Feedback &feedback)')
a2 = s.index('        int queued = 0, refused = 0;\n', a)
b2 = s.index('    void draw_fm_dual(gfx::DrawList &list) const', a2)
s = s[:a2] + r'''        fm_pend_.clear(); // v8.97: the same conflict question as paste
        fm_pend_move_ = move;
        fm_pend_clip_ = false;
        fm_pend_refused_ = 0;
        for (const std::string &src : srcs)
        {
            const std::size_t slash = src.rfind('/');
            const std::string name = slash == std::string::npos ? src : src.substr(slash + 1);
            if (fm2_cwd_ == src || fm2_cwd_.rfind(src + "/", 0) == 0) { ++fm_pend_refused_; continue; } // folder into itself
            FmPend p{src, fm2_cwd_ + "/" + name, name, false};
            if (p.dest == src) { if (move) continue; p.dest = fm_unique(fm2_cwd_, name); }
            else p.conflict = ::access(p.dest.c_str(), F_OK) == 0;
            fm_pend_.push_back(std::move(p));
        }
        fm_marks_.clear();
        PPL_I("fm", "dual %s: %zu item(s) -> %s", move ? "move" : "copy", fm_pend_.size(), fm2_cwd_.c_str());
        fm_pend_ask(feedback);
    }
''' + s[b2:]
s = rep(s, '''            if (fm_dialog_.handle(input, feedback) == ui::Event::activated &&
                fm_dialog_.choice() == 1)
                fm_delete_now(feedback);''', '''            if (fm_dialog_.handle(input, feedback) == ui::Event::activated)
            {
                if (fm_dlg_kind_ == 1) fm_pend_run(fm_dialog_.choice(), feedback); // v8.97: 0 skip, 1 keep both, 2 replace
                else if (fm_dialog_.choice() == 1) fm_delete_now(feedback);
                fm_dlg_kind_ = 0;
            }
            if (!fm_dialog_.is_open() && fm_dlg_kind_ == 1) { fm_pend_.clear(); fm_dlg_kind_ = 0; } // closed with Circle: nothing done''')
s = rep(s, '''            c.buttons = {{"Cancel"}, {"Delete", ui::ButtonKind::primary, true}};
            c.default_button = 0;
            fm_dialog_.open(std::move(c), feedback);''', '''            c.buttons = {{"Cancel"}, {"Delete", ui::ButtonKind::primary, true}};
            c.default_button = 0;
            fm_dlg_kind_ = 0; // v8.97
            fm_dialog_.open(std::move(c), feedback);''')
save('src/concepts/psplay.cpp', s)
print('patch_v897_a_names (app): ok')
