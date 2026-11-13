}
/* Forward declarations — defined later in this file or in other .inc */
void pp_gradient_header(uint32_t *fb, int h);
void rr_ps5_btn(uint32_t *fb, int x, int y, int id);

/* ==========================================================
 * ROM DOWNLOADER — scarica ROM da internet
 * ========================================================== */
static volatile int g_rom_download_status = 0;
static char g_rom_download_msg[256] = {0};
static char g_rom_download_path[512] = {0};

static int file_exists_rom(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static long file_size_rom(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) return st.st_size;
    return -1;
}

static void *rom_download_worker(void *arg) {
    const char *url = (const char *)arg;
    char path[512];
    snprintf(path, sizeof(path), "%s", g_rom_download_path);
    g_rom_download_status = 1;
    snprintf(g_rom_download_msg, sizeof(g_rom_download_msg), "DOWNLOADING...");
    FILE *out = fopen(path, "wb");
    if (!out) {
        g_rom_download_status = 3;
        snprintf(g_rom_download_msg, sizeof(g_rom_download_msg), "CANNOT CREATE FILE");
        free(arg);
        return NULL;
    }
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "curl -sL -o \"%s\" \"%s\" 2>/dev/null", path, url);
    int ret = system(cmd);
    fclose(out);
    if (ret != 0 || !file_exists_rom(path) || file_size_rom(path) < 1024) {
        g_rom_download_status = 3;
        snprintf(g_rom_download_msg, sizeof(g_rom_download_msg), "DOWNLOAD FAILED");
        remove(path);
    } else {
        g_rom_download_status = 2;
        snprintf(g_rom_download_msg, sizeof(g_rom_download_msg), "DOWNLOAD COMPLETE");
    }
    free(arg);
    return NULL;
}

/* ==========================================================
 * ROM DOWNLOADER — download reale da URL con unzip auto
 * ========================================================== */
static char g_rom_url[512] = "https://";
static int  g_rom_url_len = 8;
static int  g_rom_url_cursor = 8;
static int  g_rom_download_active = 0;
static int  g_rom_download_progress = 0;
static int  g_rom_kb_sel = 0;
static int  g_rom_dialog_open = 0;
static EmuSystem g_rom_download_sys = EMU_SYS_GB;

static const char *g_rom_kb_rows[4] = {
    "abcdefghijklmnopqrstuvwxyz",
    "0123456789-._~/:=?&%",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
    "!@#$^*()+,;[]{}|<>"
};

static void emu_download_rom_dialog(EmuSystem sys) {
    g_rom_download_sys = sys;
    g_rom_dialog_open = 1;
    g_rom_url_len = 8;
    g_rom_url_cursor = 8;
    g_rom_url[0] = 'h'; g_rom_url[1] = 't'; g_rom_url[2] = 't'; g_rom_url[3] = 'p';
    g_rom_url[4] = 's'; g_rom_url[5] = ':'; g_rom_url[6] = '/'; g_rom_url[7] = '/';
    g_rom_url[8] = 0;
    g_rom_kb_sel = 0;
    g_rom_download_active = 0;
    g_rom_download_progress = 0;
}

static void draw_rom_download_dialog(uint32_t *fb, int frame) {
    if (!g_rom_dialog_open) return;
    int pw = 900, ph = 520;
    int px = (1920 - pw) / 2, py = (1080 - ph) / 2;
    rr_fill(fb, 0, 0, 1920, 1080, RR_BGRA(0,0,0,140));
    rr_fill_round(fb, px, py, pw, ph, 20, RR_BGRA(18,20,26,245));
    rr_fill_round(fb, px, py, pw, 56, 20, RR_BGRA(255,255,255,18));
    rr_text_center(fb, px + pw/2, py + 14, "DOWNLOAD ROM", RR_BGRA(255,255,255,245), 1);

    /* URL field */
    rr_fill_round(fb, px + 30, py + 70, pw - 60, 44, 8, RR_BGRA(40,42,50,240));
    rr_text(fb, px + 44, py + 78, g_rom_url, RR_BGRA(255,255,255,230), 0);
    /* Cursor */
    if ((frame % 30) < 15) {
        int cw = rr_text_width(g_rom_url, 0);
        rr_fill(fb, px + 44 + cw, py + 76, 2, 24, 0xFFFFFFFF);
    }

    /* Keyboard */
    int kx = px + 30, ky = py + 130;
    int kcw = 28, kch = 32, kgap = 4;
    for (int r = 0; r < 4; r++) {
        const char *row = g_rom_kb_rows[r];
        int cols = strlen(row);
        int row_w = cols * kcw + (cols - 1) * kgap;
        int rx = kx + (pw - 60 - row_w) / 2;
        for (int c = 0; c < cols; c++) {
            int bx = rx + c * (kcw + kgap);
            int by = ky + r * (kch + kgap);
            int idx = r * 32 + c;
            int sel = (idx == g_rom_kb_sel);
            rr_fill_round(fb, bx, by, kcw, kch, 4,
                sel ? RR_BGRA(255,255,255,50) : RR_BGRA(255,255,255,12));
            char ch[2] = {row[c], 0};
            rr_text_center(fb, bx + kcw/2, by + 8, ch,
                sel ? 0xFFFFFFFF : RR_BGRA(200,200,200,220), 0);
        }
    }

    /* Progress / Status */
    if (g_rom_download_active) {
        char status[128];
        snprintf(status, sizeof(status), "DOWNLOADING... %d%%", g_rom_download_progress);
        rr_text_center(fb, px + pw/2, py + ph - 90, status, RR_BGRA(100,200,255,240), 1);
        int bar_w = 400, bar_h = 8;
        int bar_x = px + (pw - bar_w) / 2;
        int bar_y = py + ph - 60;
        rr_fill_round(fb, bar_x, bar_y, bar_w, bar_h, 4, RR_BGRA(255,255,255,30));
        rr_fill_round(fb, bar_x, bar_y, bar_w * g_rom_download_progress / 100, bar_h, 4, RR_BGRA(100,200,255,200));
    }

    /* Footer */
    int fy = py + ph - 34;
    rr_control(fb, px + 40, fy - 8, 0); rr_text(fb, px + 62, fy, "TYPE", RR_BGRA(190,190,190,210), 0);
    rr_control(fb, px + 140, fy - 8, 1); rr_text(fb, px + 162, fy, "DEL", RR_BGRA(190,190,190,210), 0);
    rr_control(fb, px + 240, fy - 8, 3); rr_text(fb, px + 262, fy, "CLEAR", RR_BGRA(190,190,190,210), 0);
    rr_control(fb, px + 360, fy - 8, 6); rr_text(fb, px + 382, fy, "START=GO", RR_BGRA(190,190,190,210), 0);
    rr_control(fb, px + 520, fy - 8, 7); rr_text(fb, px + 542, fy, "CLOSE", RR_BGRA(190,190,190,210), 0);
}

static void *rom_download_worker_thread(void *arg) {
    (void)arg;
    const char *sys_name = (g_rom_download_sys == EMU_SYS_GB) ? "gb" :
                           (g_rom_download_sys == EMU_SYS_MD) ? "md" :
                           (g_rom_download_sys == EMU_SYS_PS1) ? "psx" : "gb";
    char out_dir[256], tmp_path[512], cmd[1536];
    snprintf(out_dir, sizeof(out_dir), "/data/ps_play/roms/%s", sys_name);
    snprintf(tmp_path, sizeof(tmp_path), "%s/temp_rom_download", out_dir);
    mkdir(out_dir, 0777);

    g_rom_download_active = 1;
    g_rom_download_progress = 10;

    /* Download with curl, follow redirects, show progress */
    snprintf(cmd, sizeof(cmd),
        "curl -sL -o \"%s\" \"%s\" 2>/dev/null",
        tmp_path, g_rom_url);
    g_rom_download_progress = 30;
    int ret = system(cmd);
    g_rom_download_progress = 60;

    if (ret != 0) {
        g_rom_download_active = 0;
        toast("DOWNLOAD", "FAILED - check URL");
        remove(tmp_path);
        return NULL;
    }

    struct stat st;
    if (stat(tmp_path, &st) != 0 || st.st_size < 1024) {
        g_rom_download_active = 0;
        toast("DOWNLOAD", "FAILED - empty file");
        remove(tmp_path);
        return NULL;
    }
    g_rom_download_progress = 80;

    /* Auto-unzip if .zip, .7z, .rar */
    int n = strlen(g_rom_url);
    int is_zip = (n > 4 && strcasecmp(g_rom_url + n - 4, ".zip") == 0);
    int is_7z  = (n > 3 && strcasecmp(g_rom_url + n - 3, ".7z") == 0);

    if (is_zip) {
        snprintf(cmd, sizeof(cmd), "unzip -o \"%s\" -d \"%s\" 2>/dev/null", tmp_path, out_dir);
        system(cmd);
        remove(tmp_path);
        toast("DOWNLOAD", "ZIP EXTRACTED OK");
    } else if (is_7z) {
        snprintf(cmd, sizeof(cmd), "7z x -y -o\"%s\" \"%s\" 2>/dev/null", out_dir, tmp_path);
        system(cmd);
        remove(tmp_path);
        toast("DOWNLOAD", "7Z EXTRACTED OK");
    } else {
        /* Move to final destination with original filename */
        char *fname = strrchr(g_rom_url, '/');
        if (fname) fname++; else fname = "rom.bin";
        char final_path[512];
        snprintf(final_path, sizeof(final_path), "%s/%s", out_dir, fname);
        rename(tmp_path, final_path);
        toast("DOWNLOAD", "ROM SAVED OK");
    }

    g_rom_download_progress = 100;
    g_rom_download_active = 0;
    g_rom_dialog_open = 0;
    /* Rescan ROMs */
    emu_scan_roms(g_rom_download_sys);
    return NULL;
}

void draw_emulator_browser_screen(uint32_t *fb) {
    static int frame = 0;
    frame++;
    pp_gradient_header(fb, PP_UI_HEAD_H);
    pp_net_draw_header(fb, "SELECT ROM", "CHOOSE A GAME TO PLAY", frame);

    if (emu_rom_count == 0) {
        rr_text_center(fb, 960, 500, "NO ROMS FOUND", RR_BGRA(150,156,164,200), 2);
        rr_text_center(fb, 960, 540, "Place ROMs in:", RR_BGRA(120,126,134,180), 1);
        rr_text_center(fb, 960, 580, "/data/ps_play/roms/", RR_BGRA(100,106,116,200), 0);
        rr_text_center(fb, 960, 610, "/mnt/usb0/ps_play/roms/  /mnt/usb1/ps_play/roms/", RR_BGRA(100,106,116,200), 0);
        rr_text_center(fb, 960, 640, "/mnt/usb2/ps_play/roms/  /mnt/usb3/ps_play/roms/", RR_BGRA(100,106,116,200), 0);
    } else {
        pp_net_list_row rows[256];
        for (int i = 0; i < emu_rom_count; i++) {
            snprintf(rows[i].title, sizeof(rows[i].title), "%s", emu_rom_names[i]);
            rows[i].detail[0] = 0;
            rows[i].icon = 0;
        }
        pp_net_draw_rows(fb, rows, emu_rom_count, emu_rom_selected, &emu_rom_scroll, frame);
    }
    pp_net_draw_footer4(fb, "LOAD", "RESCAN", "DOWNLOAD", "BACK");
}

/* ==========================================================================
 * EMULATOR PLAYING SCREEN
 * ========================================================================== */
void draw_emulator_playing_screen(uint32_t *fb) {
    /* Framebuffer scritto da emu_run_frame() */
    emu_draw_screen(fb);

    /* Header: titolo del gioco in corso */
    rr_fill(fb, 0, 0, 1920, 56, 0xCC000000);
    {
        char hdr[128];
        const char *rom = emu_rom_paths[emu_rom_selected];
        const char *base = strrchr(rom, '/');
