# v8.10 (b): logs to the phone with a QR code
# - WebUI: GET /logs.tar returns every file in /data/ps_play/logs as one .tar archive
#   (plain ustar, built on the fly), so the phone downloads all logs with one tap.
# - App: Settings > System > "Send logs to phone" opens a panel with the QR of that link.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

w = load('src/ppcore/pp_webui.c')
w = rep(w, '''    if (strcmp(path, "/api/logs") == 0 && !is_post) {''', r'''    /* v8.10: all logs as one .tar archive (ustar), for the "Send logs to phone" QR */
    if (strcmp(path, "/logs.tar") == 0 && !is_post) {
        const char *ldir = "/data/ps_play/logs";
        char names[64][96];
        long long sizes[64];
        int nf = 0;
        long long total = 1024; /* two empty blocks at the end */
        DIR *d = opendir(ldir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != NULL && nf < 64) {
                if (e->d_name[0] == '.' || strlen(e->d_name) > 90) continue;
                char fp[256];
                snprintf(fp, sizeof(fp), "%s/%s", ldir, e->d_name);
                struct stat st;
                if (stat(fp, &st) != 0 || !S_ISREG(st.st_mode)) continue;
                snprintf(names[nf], sizeof(names[nf]), "%s", e->d_name);
                sizes[nf] = (long long)st.st_size;
                total += 512 + ((sizes[nf] + 511) / 512) * 512;
                nf++;
            }
            closedir(d);
        }
        char head[256];
        snprintf(head, sizeof(head),
                 "HTTP/1.0 200 OK\r\nContent-Type: application/x-tar\r\nContent-Length: %lld\r\n"
                 "Content-Disposition: attachment; filename=\"psplay-logs.tar\"\r\nConnection: close\r\n\r\n", total);
        send_all(fd, head, strlen(head));
        char *blk = (char *)malloc(65536);
        for (int i = 0; blk && i < nf; i++) {
            char h[512];
            memset(h, 0, sizeof(h));
            snprintf(h, 100, "psplay-logs/%s", names[i]);
            snprintf(h + 100, 8, "%07o", 0644);
            snprintf(h + 108, 8, "%07o", 0);
            snprintf(h + 116, 8, "%07o", 0);
            snprintf(h + 124, 12, "%011llo", sizes[i]);
            snprintf(h + 136, 12, "%011llo", (long long)time(NULL));
            memset(h + 148, ' ', 8);
            h[156] = '0';
            memcpy(h + 257, "ustar", 5);
            memcpy(h + 263, "00", 2);
            unsigned sum = 0;
            for (int k = 0; k < 512; k++) sum += (unsigned char)h[k];
            snprintf(h + 148, 8, "%06o", sum);
            h[155] = ' ';
            send_all(fd, h, 512);
            char fp[256];
            snprintf(fp, sizeof(fp), "%s/%s", ldir, names[i]);
            long long sent = 0;
            FILE *f = fopen(fp, "rb");
            while (f && sent < sizes[i]) {
                size_t want = (size_t)((sizes[i] - sent) < 65536 ? (sizes[i] - sent) : 65536);
                size_t r = fread(blk, 1, want, f);
                if (r == 0) break;
                send_all(fd, blk, r);
                sent += (long long)r;
            }
            if (f) fclose(f);
            if (sent < sizes[i]) { /* the file shrank: keep the archive consistent */
                memset(blk, 0, 65536);
                while (sent < sizes[i]) {
                    size_t z = (size_t)((sizes[i] - sent) < 65536 ? (sizes[i] - sent) : 65536);
                    send_all(fd, blk, z);
                    sent += (long long)z;
                }
            }
            const long long pad = ((sizes[i] + 511) / 512) * 512 - sizes[i];
            if (pad > 0) { memset(blk, 0, (size_t)pad); send_all(fd, blk, (size_t)pad); }
        }
        if (blk) { memset(blk, 0, 1024); send_all(fd, blk, 1024); free(blk); }
        goto cleanup;
    }
    if (strcmp(path, "/api/logs") == 0 && !is_post) {''')
if '#include <time.h>' not in w:
    w = '#include <time.h>\n' + w
save('src/ppcore/pp_webui.c', w)

s = load('src/concepts/psplay.cpp')
# new settings row (control table, at the end: fixed index 54)
s = rep(s, '''            {T("Upscaling strength", "Intensità upscaling"), &fsr_sharp_, 0, 3, nullptr}, // v7.95''',
        '''            {T("Upscaling strength", "Intensità upscaling"), &fsr_sharp_, 0, 3, nullptr}, // v7.95
            {T("Send logs to phone", "Invia i log al telefono"), &logqr_row_, 0, 0, kJbNames}, // v8.10''')
s = rep(s, '''        Row rows[54]; // v7.95: + intensità upscaling''', '''        Row rows[55]; // v8.10: + send logs to phone''')
s = rep(s, '''        rows[53] = {T("Upscaling strength", "Intensità upscaling"), ""}; // v8.02''',
        '''        rows[54] = {T("Send logs to phone", "Invia i log al telefono"), ""}; // v8.10
        std::snprintf(rows[54].value, 32, "%s", T("Show QR", "Mostra QR"));
        rows[53] = {T("Upscaling strength", "Intensità upscaling"), ""}; // v8.02''')
s = rep(s, '''            {20, 49, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // sistema (v7.78: + 49)''',
        '''            {20, 49, 54, 21, 30, 22, 24, 25, 27, 28, 29, -1}};  // system (v8.10: + 54 logs QR)''')
s = rep(s, '''            else if (settings_sel_ == 31)
                wallpick_open(feedback);''', '''            else if (settings_sel_ == 31)
                wallpick_open(feedback);
            else if (settings_sel_ == 54) // v8.10: logs to the phone
            {
                logqr_open_ = true;
                feedback.play(audio::Cue::modal_open, 0.85f);
            }''')
s = rep(s, '''        case Page::settings:
            if (wallpick_open_) { wallpick_update(input, feedback); break; }''',
        '''        case Page::settings:
            if (logqr_open_) // v8.10
            {
                if (input.is_pressed(Action::back) || input.is_pressed(Action::confirm))
                {
                    logqr_open_ = false;
                    page_ate_back_ = true;
                    feedback.play(audio::Cue::modal_close, 0.8f);
                }
                break;
            }
            if (wallpick_open_) { wallpick_update(input, feedback); break; }''')
s = rep(s, '''        draw_wallpick_wrap(frame);     // v8.00''', '''        draw_wallpick_wrap(frame);     // v8.00
        if (logqr_open_)               // v8.10: logs QR panel
        {
            gfx::DrawList &ol = frame.overlay;
            const ui::Fonts &fonts = context_.fonts;
            ol.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x02040a, 0.85f));
            const Rect card{610, 170, 700, 740};
            ol.rounded_rect(card, 32, Color::rgb(0x111318, 0.98f));
            ui::text(ol, fonts.display, T("Send logs to phone", "Invia i log al telefono"), card.cx(),
                     card.y + 76, 38, kWhite, gfx::Align::center);
            const std::string url = webpanel_.url() + "/logs.tar";
            ol.rounded_rect({card.cx() - 170, card.y + 120, 340, 340}, 20, kWhite);
            draw_qr_small(ol, url, card.cx() - 150, card.y + 140, 300);
            ui::paragraph(ol, fonts.regular,
                          T("Scan it: the phone downloads every log in one file (psplay-logs.tar). "
                            "Send that file when you report a problem.",
                            "Scansionalo: il telefono scarica tutti i log in un file (psplay-logs.tar). "
                            "Manda quel file quando segnali un problema."),
                          card.x + 60, card.y + 520, 22, card.w - 120, 32, kWhite.with_alpha(0.7f), 4);
            ui::text(ol, fonts.regular, url.c_str(), card.cx(), card.y + 670, 18,
                     kWhite.with_alpha(0.45f), gfx::Align::center);
            draw_hint_line(ol, fonts.regular, T("Circle: close", "Cerchio: chiudi"), card.cx(),
                           card.y + card.h - 26, 20, kWhite.with_alpha(0.55f), gfx::Align::center);
        }''')
s = rep(s, '''    bool wallpick_open_ = false;''', '''    bool wallpick_open_ = false;
    bool logqr_open_ = false; int logqr_row_ = 0; // v8.10''')
save('src/concepts/psplay.cpp', s)
print('patch_v810_b_logs_qr: ok')
