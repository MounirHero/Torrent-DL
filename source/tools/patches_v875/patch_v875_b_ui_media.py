# v8.75 (b): interface and media fixes from the v8.74 test.
#  Settings: the "?" on subpage rows was the "single right angle quote" glyph (U+203A), missing in the app font (checked in
#   the .huifont glyph tables; middle dot, black circle, check mark and right arrow are there); a drawn down chevron next to
#   the number of settings instead, and a middle dot in the path next to the tabs.
#  Torrent: the QR overlapped the line under the header - smaller and higher.
#  Music: no progress bar at the top; content higher; the mini player above the button hints.
#  Recent: newest first; local videos get their picture.
#  Download folder: USB drives detected with opendir (stat can fail in the sandbox while opendir works - the ROMs on
#   /mnt/usb0 are found that way); labels "USB 1 (usb0)".
#  File manager: copy from an FTP share to the console (v8.74 log: "copy from share ftp://... rc -1" - the downloader has
#   no FTP): libcurl download on a worker with progress.
#  Downloads: the page drawn is dl_rebuild's list (v8.65 had changed draw_downloads, no longer used): sections In progress,
#   Completed, Failed or canceled with counts, then the torrent sections.
#  News: PSX-Place answers 403 to the app - removed from the default feeds.
#  Gallery: a huge PNG decoded at full size ran out of memory (v8.74 crash: SIGILL in operator new on photo_texture). Size
#   read first: big PNG / WebP decoded reduced through FFmpeg, absurd sizes refused; any other format (TIFF, TGA, HEIC,
#   AVIF, ICO, ...) tried through FFmpeg; the gallery and file manager list those extensions.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
# settings chevron and the missing glyphs
s = rep(s, r'''                ui::text(list, fonts.regular, (std::to_string(cnt) + T(" settings", " impostazioni")).c_str(), 1660, y + 36, 22,''',
        r'''                ui::text(list, fonts.regular, (std::to_string(cnt) + T(" settings", " impostazioni")).c_str(), 1806, y + 36, 22, // v8.75: next to the chevron''')
s = rep(s, r'''                ui::text(list, fonts.semibold, "\xE2\x80\xBA", 1840, y + 40, 36, sel ? page_accent_ : kWhite.with_alpha(0.5f), gfx::Align::right);''',
        r'''                { // v8.75: a drawn down chevron (the font has no arrow glyph: it showed "?")
                    const float cx = 1834.0f, cy = y + 29.0f;
                    const float tri[6] = {cx - 10.0f, cy - 6.0f, cx + 10.0f, cy - 6.0f, cx, cy + 7.0f};
                    list.polygon(tri, 3, sel ? page_accent_ : kWhite.with_alpha(0.5f));
                }''')
s = rep(s, r'''(std::string("\xE2\x80\xBA  ") + set_sub_name(set_sub_)).c_str()''', r'''(std::string("\xC2\xB7  ") + set_sub_name(set_sub_)).c_str()''')
# only U+203A is missing from the app font (checked in inter-*.huifont); black circle, check mark and right arrow are there
assert r'\xE2\x80\xBA' not in s
# torrent QR
s = rep(s, r'''            draw_qr_small(list, webpanel_.url(), 1824 - 132, 96, 132);
            ui::text(list, context_.fonts.regular, T("Add from the phone", "Aggiungi dal telefono"), 1824 - 150, 132, 17,''', r'''            draw_qr_small(list, webpanel_.url(), 1824 - 108, 84, 108); // v8.75: smaller and higher, clear of the line below
            ui::text(list, context_.fonts.regular, T("Add from the phone", "Aggiungi dal telefono"), 1824 - 122, 120, 17,''')
s = rep(s, r'''            ui::text(list, context_.fonts.regular, T("magnets and .torrent files", "magnet e file .torrent"), 1824 - 150, 158, 15,''', r'''            ui::text(list, context_.fonts.regular, T("magnets and .torrent files", "magnet e file .torrent"), 1824 - 122, 144, 15,''')
# music
s = rep(s, '''            music_list_.set_bounds({kMargin, 300, 1080, 620}); // v8.66: list on the left, "Now playing" on the right''',
        '''            music_list_.set_bounds({kMargin, 250, 1080, 590}); // v8.75: higher (no top progress bar), clear of the mini player''')
s = rep(s, '''        const Rect card{1200, 300, 624, 620};''', '''        const Rect card{1200, 232, 624, 616}; // v8.75: higher''')
s = rep(s, '''        // ora in ascolto: titolo, tempo, barra (la musica continua anche fuori pagina)
        const float y = 226.0f;
        if (bgm_on_)''', '''        // v8.75: no "now playing" bar at the top any more (the card on the right and the mini player show it)
        const float y = 226.0f;
        if (false && bgm_on_)''')
s = rep(s, '''            const Rect bar{kMargin, 952, 1824 - 2 * kMargin + kMargin, 104};''', '''            const Rect bar{kMargin, 862, 1824 - 2 * kMargin + kMargin, 104}; // v8.75: above the button hints''')
# recent
s = rep(s, '''            history_.push_back({s.substr(p1 + 1, p2 - p1 - 1), s.substr(p2 + 1)});''', '''            history_.insert(history_.begin(), {s.substr(p1 + 1, p2 - p1 - 1), s.substr(p2 + 1)}); // v8.75: newest first''')
s = rep(s, '''            if (!remote && fm_type(h.second, false) == FType::image)
            {
                tex = cc.texture_if_ready(h.second);''', '''            if (!remote && (fm_type(h.second, false) == FType::image || fm_type(h.second, false) == FType::video)) // v8.75: + local videos
            {
                tex = cc.texture_if_ready(h.second);''')
# USB download folder
s = rep(s, '''                    struct stat dst {};
                    if (::stat(drive.c_str(), &dst) != 0)
                    {''', '''                    DIR *dd = ::opendir(drive.c_str()); // v8.75: opendir (stat can fail in the sandbox)
                    if (dd) ::closedir(dd);
                    if (!dd)
                    {''')
s = rep(s, '''        std::snprintf(rows[85].value, 32, "%s", dl_dir_sel_ == 0 ? T("Console", "Console") : ("USB " + std::to_string(dl_dir_sel_)).c_str());''',
        '''        std::snprintf(rows[85].value, 32, "%s", dl_dir_sel_ == 0 ? T("Console", "Console") : ("USB " + std::to_string(dl_dir_sel_) + " (usb" + std::to_string(dl_dir_sel_ - 1) + ")").c_str());''')
dh = load('src/psplay/download.hpp')
dh = rep(dh, '''            struct stat st {};
            if (::stat(drive.c_str(), &st) != 0) s.clear();
            else { ::mkdir((drive + "/ps_play").c_str(), 0755); ::mkdir(s.c_str(), 0755); }''', '''            DIR *dd = ::opendir(drive.c_str()); // v8.75: opendir (stat can fail in the sandbox)
            if (!dd) s.clear();
            else { ::closedir(dd); ::mkdir((drive + "/ps_play").c_str(), 0755); ::mkdir(s.c_str(), 0755); }''')
if '#include <dirent.h>' not in dh: dh = dh.replace('#include <sys/stat.h>', '#include <sys/stat.h>\n#include <dirent.h>', 1)
save('src/psplay/download.hpp', dh)
# FTP -> console copy
fh = load('src/ppcore/pp_ftp.h')
i = fh.rindex('#ifdef __cplusplus\n}')
fh = fh[:i] + 'int pp_ftp_get(const char *url, const char *local, volatile long long *done); /* v8.75: download a file */\n' + fh[i:]
save('src/ppcore/pp_ftp.h', fh)
save('src/ppcore/pp_ftp.c', load('src/ppcore/pp_ftp.c') + r'''
/* v8.75: download one file over FTP to a local path (the downloader has no FTP) */
struct get_ctx { FILE *out; volatile long long *done; long long got; };
static size_t on_write_file(char *buf, size_t sz, size_t nm, void *ud)
{
    struct get_ctx *g = (struct get_ctx *)ud;
    const size_t w = fwrite(buf, 1, sz * nm, g->out);
    g->got += (long long)w;
    if (g->done) *g->done = g->got;
    return w;
}
int pp_ftp_get(const char *url, const char *local, volatile long long *done)
{
    FILE *out = fopen(local, "wb");
    if (!out) return -1;
    CURL *c = curl_easy_init();
    if (!c) { fclose(out); return -2; }
    struct get_ctx g = {out, done, 0};
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_write_file);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &g);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
    const CURLcode rc = curl_easy_perform(c);
    curl_easy_cleanup(c);
    fclose(out);
    if (rc != CURLE_OK) { remove(local); return -10 - (int)rc; }
    return 0;
}
''')
s = rep(s, '''                if (is_ftp(full)) { char fu[3600]; pp_ftp_url_escape(full.c_str(), fu, sizeof(fu)); url = fu; }
                const int rc = start_download(ce.name, url, psplay::Downloader::kDir());''', '''                if (is_ftp(full)) // v8.75: FTP has its own copy (the downloader cannot read ftp://)
                {
                    if (up_state_.load() == 1) { fm_flash_ = T("A copy is already running", "Una copia e' gia' in corso"); return; }
                    char fu[3600];
                    pp_ftp_url_escape(full.c_str(), fu, sizeof(fu));
                    const std::string dest = std::string(psplay::Downloader::kDir()) + "/" + ce.name, name = ce.name, src_url = fu;
                    up_state_.store(1);
                    up_dir_ = 1;
                    up_done_ = 0;
                    { std::lock_guard<std::mutex> lk(up_mx_); up_name_ = name; up_total_ = 0; }
                    std::thread([this, src_url, dest, name] {
                        psplay::log::thread_enter("fm_ftp_get");
                        const int rc = pp_ftp_get(src_url.c_str(), dest.c_str(), &up_done_);
                        PPL_I("fm", "FTP copy to the console %s -> %s: rc %d", name.c_str(), dest.c_str(), rc);
                        { std::lock_guard<std::mutex> lk(up_mx_); up_result_ = rc == 0 ? std::string("Copied to the console: ") + name + "  \\xC2\\xB7  " + dest
                                                                                            : std::string("FTP copy failed (") + std::to_string(rc) + "): " + name; }
                        up_state_.store(2);
                    }).detach();
                    feedback.play(audio::Cue::select, 0.85f);
                    return;
                }
                const int rc = start_download(ce.name, url, psplay::Downloader::kDir());''')
s = rep(s, '''                up_state_.store(1);
                up_done_ = 0;
                if (!psplay::spawn_worker("fm_upload", &PsPlay::up_worker, new UpJob{this, srcs, files_cwd_}))''', '''                up_state_.store(1);
                up_dir_ = 0;
                up_done_ = 0;
                if (!psplay::spawn_worker("fm_upload", &PsPlay::up_worker, new UpJob{this, srcs, files_cwd_}))''')
s = rep(s, '''            const int pct = up_total_ > 0 ? static_cast<int>(100 * up_done_ / up_total_) : 0;
            fm_flash_ = std::string(T("Copying to the PC: ", "Copia sul PC: ")) + up_name_ + "  " + std::to_string(std::clamp(pct, 0, 100)) + "%";''', '''            const int pct = up_total_ > 0 ? static_cast<int>(100 * up_done_ / up_total_) : 0;
            char mbs[32];
            std::snprintf(mbs, sizeof(mbs), "%.1f MB", up_done_ / 1048576.0);
            fm_flash_ = std::string(up_dir_ == 1 ? T("Copying to the console: ", "Copia sulla console: ") : T("Copying to the PC: ", "Copia sul PC: ")) + up_name_ + "  " +
                        (up_total_ > 0 ? std::to_string(std::clamp(pct, 0, 100)) + "%" : std::string(mbs)); // v8.75''')
s = rep(s, '''    volatile long long up_done_ = 0;''', '''    volatile long long up_done_ = 0;
    int up_dir_ = 0; // v8.75: 0 console -> PC, 1 PC -> console''')
# downloads page: sections
a = s.index('''        {
            ui::ListItem h;
            h.title = T("Files  (", "File  (") + std::to_string(n) + "/" + std::to_string(PP_DL_MAX_ITEMS) + ")";''')
b = s.index('''        rebuild_keep(dl_list_, std::move(v));''', a)
s = s[:a] + r'''        // v8.75: clear sections - In progress, Completed, Failed or canceled - then the torrent sections
        static const char *kState[] = {"queued", "downloading", "paused", "completed", "error", "canceled"};
        std::vector<ui::ListItem> act, done, bad;
        for (int i = 0; i < n; ++i)
        {
            const pp_dl_info &d = info[i];
            ui::ListItem it;
            it.title = d.label[0] ? d.label : d.dest;
            std::string sub = kState[std::clamp(d.state, 0, 5)];
            sub += "  \xC2\xB7  " + mb(d.have) + (d.total > 0 ? " / " + mb(d.total) : "");
            if (d.state == PP_DL_ACTIVE)
            {
                char sp[32];
                std::snprintf(sp, sizeof(sp), "  \xC2\xB7  %.0f KB/s", d.kbps);
                sub += sp;
            }
            if (d.source[0]) sub += std::string("  \xC2\xB7  ") + d.source;
            if (d.err[0]) sub += std::string("  \xC2\xB7  ") + d.err;
            it.subtitle = sub;
            if (d.total > 0) it.value = std::to_string(static_cast<int>(100.0 * d.have / d.total)) + "%";
            it.badge = d.state == PP_DL_PAUSED ? "PAUSED" : d.state == PP_DL_DONE ? "DONE" : dl_blocked(d) ? "RESOLVE" : d.state == PP_DL_ERROR ? "ERROR" : "";
            it.tag = d.id;
            if (d.state == PP_DL_DONE) done.push_back(std::move(it));
            else if (d.state == PP_DL_ERROR || d.state == 5) bad.push_back(std::move(it));
            else act.push_back(std::move(it));
        }
        auto section = [&](const std::string &title, std::vector<ui::ListItem> &items, const char *empty) {
            ui::ListItem h;
            h.title = title + "  (" + std::to_string(items.size()) + ")";
            h.header = true;
            v.push_back(std::move(h));
            if (items.empty()) { ui::ListItem e; e.title = std::string("   ") + empty; e.header = true; v.push_back(std::move(e)); }
            for (auto &it : items) v.push_back(std::move(it));
        };
        section(T("In progress", "In corso"), act, T("Nothing downloading. Square: download from a link", "Nessun download. Quadrato: scarica da un link"));
        section(T("Completed", "Completati"), done, T("No completed downloads", "Nessun download completato"));
        section(T("Failed or canceled", "Falliti o annullati"), bad, T("None", "Nessuno"));
        add_bt_sections(v); // torrents: downloading / paused or failed / completed
''' + s[b:]
# news
s = rep(s, '''        if (v.empty()) v = {"https://wololo.net/feed/", "https://www.psx-place.com/forums/-/index.rss", "https://www.psxhax.com/forums/-/index.rss"};''',
        '''        if (v.empty()) v = {"https://wololo.net/feed/", "https://www.psxhax.com/forums/-/index.rss"}; // v8.75: PSX-Place answers 403''')
# gallery: more image types
more = r'"tif", "tiff", "tga", "heic", "heif", "avif", "jfif", "ico", "jp2", "pcx", "ppm", "pgm", "pbm", "dds", "psd"'
s = rep(s, '''        return has_ext(name, {"jpg", "jpeg", "png", "webp", "gif", "bmp"});''', '''        return has_ext(name, {"jpg", "jpeg", "png", "webp", "gif", "bmp", ''' + more + '''}); // v8.75''')
s = rep(s, '''            if (has_ext(media_path_.c_str(), {"jpg", "jpeg", "png", "webp", "gif", "bmp"}))''', '''            if (has_ext(media_path_.c_str(), {"jpg", "jpeg", "png", "webp", "gif", "bmp", ''' + more + '''})) // v8.75''')
s = rep(s, '''        if (has_ext(name, {"jpg", "jpeg", "png", "bmp", "gif", "webp"}))''', '''        if (has_ext(name, {"jpg", "jpeg", "png", "bmp", "gif", "webp", ''' + more + '''})) // v8.75''')
save('src/concepts/psplay.cpp', s)
im = load('src/psplay/image.hpp')
im = rep(im, '''    unsigned char magic[12] = {0};
    std::fread(magic, 1, sizeof(magic), f);
    std::fclose(f);
    if (magic[0] == 0x89 && magic[1] == 'P')
        return png_decode(path, rgba, w, h) || image_decode_ffmpeg(path, rgba, w, h);
    if (!std::memcmp(magic, "RIFF", 4) && !std::memcmp(magic + 8, "WEBP", 4))
        return image_decode_ffmpeg(path, rgba, w, h); // v7.28''', '''    unsigned char magic[32] = {0};
    std::fread(magic, 1, sizeof(magic), f);
    std::fclose(f);
    if (magic[0] == 0x89 && magic[1] == 'P')
    {
        // v8.75: size first - a huge PNG decoded at full size ran out of memory (SIGILL in operator new, v8.74 log)
        const unsigned long long pw = (static_cast<unsigned>(magic[16]) << 24) | (magic[17] << 16) | (magic[18] << 8) | magic[19];
        const unsigned long long ph = (static_cast<unsigned>(magic[20]) << 24) | (magic[21] << 16) | (magic[22] << 8) | magic[23];
        if (pw * ph > 150000000ULL) return false; // absurd sizes: refused, the caller shows the icon
        if (max_side > 0 && (pw * ph > 16000000ULL || pw > static_cast<unsigned long long>(max_side) * 2 || ph > static_cast<unsigned long long>(max_side) * 2))
            return image_decode_ffmpeg_max(path, rgba, w, h, max_side);
        return png_decode(path, rgba, w, h) || image_decode_ffmpeg(path, rgba, w, h);
    }
    if (!std::memcmp(magic, "RIFF", 4) && !std::memcmp(magic + 8, "WEBP", 4))
        return max_side > 0 ? image_decode_ffmpeg_max(path, rgba, w, h, max_side) : image_decode_ffmpeg(path, rgba, w, h); // v7.28 / v8.75''')
im = rep(im, '''        return jpeg_decode(path, rgba, w, h) || image_decode_ffmpeg(path, rgba, w, h);
    }
    return false;
}''', '''        return jpeg_decode(path, rgba, w, h) || image_decode_ffmpeg(path, rgba, w, h);
    }
    // v8.75: any other format (TIFF, TGA, BMP, GIF, HEIC, AVIF, ICO, ...): whatever FFmpeg can read
    return max_side > 0 ? image_decode_ffmpeg_max(path, rgba, w, h, max_side) : image_decode_ffmpeg(path, rgba, w, h);
}''')
save('src/psplay/image.hpp', im)
print('patch_v875_b_ui_media: ok')
