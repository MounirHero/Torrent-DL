/* PS Play ppbt - Bluetooth audio helper (payload) based on FGG-PlayPods / FGG-PlayPods-GUI by StonedModder, the creator
 * of the original project (GPLv3, see LICENSE.PlayPods - all credit for the Bluetooth/A2DP stack goes to him). Sends the PS5's sound to Bluetooth headphones/speakers (A2DP, SBC) through the console's own
 * Bluetooth controller. No GUI of its own: PS Play's Bluetooth page drives it through files in /data/ps_play/bt:
 *   cmd        written by PS Play, one command per write, deleted here once read:
 *              scan | connect <index> | reconnect <AA:BB:CC:DD:EE:FF> | disconnect | quit
 *   state      written here (tmp + rename) about twice a second:
 *              status=idle|scanning|connecting|streaming|error  msg=<text>  connected=<addr>|<name>
 *              dev=<index>|<addr>|<name>|<rssi>|<class>  (one per device found by the last scan)
 *   keys/<addr>.key  link key of each paired device (saved devices = these files; forget = delete)
 *   names.txt  <addr>|<name> of saved devices      last.txt  address of the last device used
 *   autoconnect  "1" = connect to last.txt when the helper starts                                   */
#include "a2dp.h"
#include "bt.h"
#include "capture.h"
#include "gui.h"
#include "log.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

extern void sceKernelSetProcessName(const char *name);
void bt_select_addr(const unsigned char addr[6]);

#define DIR_BT "/data/ps_play/bt"
static char g_status[24] = "idle", g_msg[160] = "", g_conn[96] = "";
static int g_quit = 0;
static long g_last_pub = 0;

static long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}
static void addr_text(const unsigned char *a, char *out)
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", a[5], a[4], a[3], a[2], a[1], a[0]);
}
static int addr_parse(const char *s, unsigned char *a)
{
    unsigned v[6];
    if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return 0;
    for (int i = 0; i < 6; i++) a[5 - i] = (unsigned char)v[i];
    return 1;
}
static void key_path_for(const char *addr, char *out, size_t cap)
{
    char a[18];
    snprintf(a, sizeof a, "%s", addr);
    for (char *p = a; *p; p++) if (*p == ':') *p = '-';
    snprintf(out, cap, DIR_BT "/keys/%s.key", a);
}
static void publish(int force)
{
    if (!force && now_ms() - g_last_pub < 450) return;
    g_last_pub = now_ms();
    FILE *f = fopen(DIR_BT "/state.tmp", "w");
    if (!f) return;
    fprintf(f, "status=%s\nmsg=%s\nconnected=%s\ntime=%ld\nver=1001\n", g_status, g_msg, g_conn, (long)time(NULL)); /* v9.69 */
    for (int i = 0; i < bt_device_count(); i++) {
        const bt_device *d = bt_device_get(i);
        char a[18];
        if (!d || !d->valid) continue;
        addr_text(d->addr, a);
        fprintf(f, "dev=%d|%s|%s|%d|%06X\n", i, a, d->name[0] ? d->name : "(no name)", (int)d->rssi, d->cod);
    }
    fclose(f);
    rename(DIR_BT "/state.tmp", DIR_BT "/state");
}
static void set_status(const char *st, const char *msg)
{
    snprintf(g_status, sizeof g_status, "%s", st);
    snprintf(g_msg, sizeof g_msg, "%s", msg ? msg : "");
    log_line("state: %s %s", g_status, g_msg);
    publish(1);
}
static void save_name(const char *addr, const char *name)
{
    char lines[64][128];
    int n = 0;
    FILE *f = fopen(DIR_BT "/names.txt", "r");
    if (f) {
        while (n < 63 && fgets(lines[n], sizeof lines[n], f))
            if (strncmp(lines[n], addr, 17) != 0) n++;
        fclose(f);
    }
    snprintf(lines[n++], sizeof lines[0], "%s|%s\n", addr, name);
    if ((f = fopen(DIR_BT "/names.txt", "w"))) {
        for (int i = 0; i < n; i++) fputs(lines[i], f);
        fclose(f);
    }
    if ((f = fopen(DIR_BT "/last.txt", "w"))) { fprintf(f, "%s\n", addr); fclose(f); }
}
static int read_cmd(char *out, size_t cap)
{
    FILE *f = fopen(DIR_BT "/cmd", "r");
    if (!f) return 0;
    out[0] = 0;
    if (!fgets(out, (int)cap, f)) out[0] = 0;
    fclose(f);
    unlink(DIR_BT "/cmd");
    out[strcspn(out, "\r\n")] = 0;
    return out[0] != 0;
}
/* called by the Bluetooth code while it waits or streams */
static char g_pending[128]; /* PS Play v9.68: a command read inside gui_tick is kept for the main loop */
void gui_tick(void)
{
    char c[128];
    publish(0);
    if (!g_pending[0] && read_cmd(c, sizeof c)) {
        if (strcmp(c, "disconnect") && strcmp(c, "quit")) {
            snprintf(g_pending, sizeof g_pending, "%s", c); /* scan / connect / reconnect: main loop */
        } else {
            set_status("idle", "Disconnected");
            bt_stop();
            log_close();
            unlink(DIR_BT "/lock");
            _exit(0); /* PS Play starts the helper again when it is needed */
        }
    }
    utimes(DIR_BT "/lock", NULL);
}
static void stream_to(const char *addr, const char *name, int capturing)
{
    set_status("streaming", name);
    snprintf(g_conn, sizeof g_conn, "%s|%s", addr, name);
    publish(1);
    if (!a2dp_start()) {
        g_conn[0] = 0;
        set_status("error", "The device did not accept the audio stream");
        return;
    }
    a2dp_stream(capturing);
    a2dp_stop();
    g_conn[0] = 0;
    set_status("idle", "Device disconnected");
}
int main(void)
{
    int capturing;
    char c[128];
    sceKernelSetProcessName("ppbt.elf");
    mkdir("/data/ps_play", 0777);
    mkdir(DIR_BT, 0777);
    mkdir(DIR_BT "/keys", 0777);
    /* v9.70: the log goes into PS Play's logs folder, so it travels with the exported logs */
    mkdir("/data/ps_play/logs", 0777);
    if (!log_open("/data/ps_play/logs", "/data/ps_play/logs/ppbt.log")) return 1;
    {
        struct stat st;
        if (stat(DIR_BT "/lock", &st) == 0 && time(NULL) - st.st_mtime < 10) { log_line("already running"); return 0; }
        int fd = open(DIR_BT "/lock", O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) close(fd);
    }
    log_line("ppbt (PS Play, FGG-PlayPods based) started");
    bt_set_tick(gui_tick);
    capturing = capture_open();
    if (capturing < 0) log_line("audio capture unavailable");
    if (!bt_start()) {
        set_status("error", "The Bluetooth controller did not answer");
        unlink(DIR_BT "/lock");
        return 1;
    }
    set_status("idle", capturing < 0 ? "Ready (no audio capture)" : "Ready");
    /* auto-connect to the last device */
    {
        FILE *f = fopen(DIR_BT "/autoconnect", "r");
        int on = 0;
        if (f) { on = fgetc(f) == '1'; fclose(f); }
        char last[32] = "";
        if (on && (f = fopen(DIR_BT "/last.txt", "r"))) {
            if (!fgets(last, sizeof last, f)) last[0] = 0;
            fclose(f);
            last[strcspn(last, "\r\n")] = 0;
        }
        if (last[0]) {
            unsigned char a[6];
            char kp[128];
            key_path_for(last, kp, sizeof kp);
            if (addr_parse(last, a)) {
                set_status("connecting", last);
                bt_select_addr(a);
                if (bt_connect(kp)) stream_to(last, last, capturing);
                else set_status("idle", "Auto-connect: the last device did not answer");
                bt_stop();
                bt_start();
            }
        }
    }
    while (!g_quit) {
        bt_poll(50);
        gui_tick();
        if (g_pending[0]) { snprintf(c, sizeof c, "%s", g_pending); g_pending[0] = 0; }
        else if (!read_cmd(c, sizeof c)) continue;
        log_line("cmd: %s", c);
        if (!strcmp(c, "scan")) {
            if (!bt_scan_start()) { set_status("error", "Scan failed"); continue; }
            set_status("scanning", "Searching - put the device in pairing mode");
            long end = now_ms() + 28000; /* v9.73: inquiry (~10 s) + Remote Name Requests */
            while (!bt_scan_poll() && now_ms() < end) publish(0);
            set_status("idle", bt_device_count() ? "Scan finished" : "No devices found");
        } else if (!strncmp(c, "connect ", 8)) {
            const int idx = atoi(c + 8);
            const bt_device *d = bt_device_get(idx);
            if (!d) { set_status("error", "Unknown device"); continue; }
            char a[18], kp[128];
            addr_text(d->addr, a);
            key_path_for(a, kp, sizeof kp);
            set_status("connecting", d->name);
            if (bt_connect_device(idx, kp)) {
                save_name(a, d->name[0] ? d->name : a);
                stream_to(a, d->name[0] ? d->name : a, capturing);
            } else
                set_status("error", "Pairing/connection failed - switch the device off and on, then retry");
            bt_stop();
            bt_start();
        } else if (!strncmp(c, "reconnect ", 10)) {
            unsigned char a[6];
            char kp[128];
            const char *addr = c + 10;
            if (!addr_parse(addr, a)) { set_status("error", "Bad address"); continue; }
            key_path_for(addr, kp, sizeof kp);
            set_status("connecting", addr);
            bt_select_addr(a);
            if (bt_connect(kp)) {
                save_name(addr, addr);
                stream_to(addr, addr, capturing);
            } else
                set_status("error", "The device did not answer - is it on and in range?");
            bt_stop();
            bt_start();
        } else if (!strcmp(c, "quit")) {
            g_quit = 1;
        }
    }
    bt_stop();
    if (capturing > 0) capture_close();
    set_status("idle", "Helper stopped");
    unlink(DIR_BT "/lock");
    log_close();
    return 0;
}
