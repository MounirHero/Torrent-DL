/* ppd - PS Play's resident service (payload), phase 1: music that keeps playing after PS Play is closed.
 * Sent to elfldr :9021 by PS Play; one instance (flock on /data/ps_play/ppd/lock). Driven through files:
 *   /data/ps_play/ppd/cmd       one command per write, deleted once read:
 *       play <index> <seconds>   (the playlist is /data/ps_play/ppd/playlist.txt, one path per line)
 *       pause | resume | toggle | next | prev | stop | vol <0-100> | quit
 *   /data/ps_play/ppd/state     written about twice a second: status, track, title, pos, dur, vol, pad, time, ver
 * Decoders: dr_mp3, dr_flac, stb_vorbis (already in PS Play's tree), WAV PCM read directly; resampled to 48 kHz stereo.
 * Experimental: L3+R3 held 1 s = pause/resume, 3 s = stop (if the running game lets a second reader open the pad). */
#define DR_MP3_IMPLEMENTATION
#include "../../../src/audio/dr_mp3.h"
#define DR_FLAC_IMPLEMENTATION
#include "../../../src/audio/dr_flac.h"
#define STB_VORBIS_NO_PUSHDATA_API
#include "../../../src/third_party/stb/stb_vorbis.inc"

#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define DIR_PPD "/data/ps_play/ppd"
#define VER "1"

int sceAudioOutInit(void);
int sceAudioOutOpen(int user, int type, int index, unsigned len, unsigned freq, unsigned param);
int sceAudioOutOutput(int handle, const void *buf);
int sceAudioOutClose(int handle);
int sceUserServiceInitialize(void *);
int sceUserServiceGetForegroundUser(int *user);
/* v1.005: elevate before opening the audio output. ppd was launched as a plain elfldr payload with no privileges,
 * so sceAudioOutOpen failed and the service died at once (no ppd.log, no sound). The other payloads (bckscan, cheats)
 * all elevate; ppd never did. These are the ps5-payload-sdk kernel helpers. */
#include <ps5/kernel.h>
int scePadInit(void);
int scePadOpen(int user, int type, int index, void *param);
int scePadReadState(int handle, void *data);
void sceKernelSetProcessName(const char *name);
typedef struct { char unused[45]; char message[3075]; } notify_request_t;
int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);

static FILE *g_log;
static void plog(const char *fmt, ...)
{
    if (!g_log) g_log = fopen(DIR_PPD "/ppd.log", "a");
    if (!g_log) return;
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    fprintf(g_log, "%02d:%02d:%02d ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}
static void notify(const char *msg)
{
    notify_request_t r;
    memset(&r, 0, sizeof r);
    snprintf(r.message, sizeof r.message, "%s", msg);
    sceKernelSendNotificationRequest(0, &r, sizeof r, 0);
}

/* ---- a decoded source: interleaved stereo float at its own rate ---- */
enum { SRC_NONE, SRC_MP3, SRC_FLAC, SRC_OGG, SRC_WAV };
typedef struct {
    int kind, rate, ch;
    drmp3 mp3;
    drflac *flac;
    stb_vorbis *ogg;
    FILE *wav;
    long wav_data, wav_end;
    double dur;
    unsigned long long done; /* frames read */
} Src;

static void src_close(Src *s)
{
    if (s->kind == SRC_MP3) drmp3_uninit(&s->mp3);
    if (s->flac) drflac_close(s->flac);
    if (s->ogg) stb_vorbis_close(s->ogg);
    if (s->wav) fclose(s->wav);
    memset(s, 0, sizeof *s);
}
static int ends_with(const char *p, const char *e)
{
    size_t a = strlen(p), b = strlen(e);
    if (a < b) return 0;
    for (size_t i = 0; i < b; ++i) { char c = p[a - b + i]; if (c >= 'A' && c <= 'Z') c += 32; if (c != e[i]) return 0; }
    return 1;
}
static int src_open(Src *s, const char *path)
{
    memset(s, 0, sizeof *s);
    if (ends_with(path, ".mp3"))
    {
        if (!drmp3_init_file(&s->mp3, path, NULL)) return 0;
        s->kind = SRC_MP3; s->rate = (int)s->mp3.sampleRate; s->ch = (int)s->mp3.channels;
        drmp3_uint64 n = drmp3_get_pcm_frame_count(&s->mp3);
        s->dur = s->rate ? (double)n / s->rate : 0;
        return 1;
    }
    if (ends_with(path, ".flac"))
    {
        s->flac = drflac_open_file(path, NULL);
        if (!s->flac) return 0;
        s->kind = SRC_FLAC; s->rate = (int)s->flac->sampleRate; s->ch = s->flac->channels;
        s->dur = s->rate ? (double)s->flac->totalPCMFrameCount / s->rate : 0;
        return 1;
    }
    if (ends_with(path, ".ogg"))
    {
        int err = 0;
        s->ogg = stb_vorbis_open_filename(path, &err, NULL);
        if (!s->ogg) return 0;
        stb_vorbis_info i = stb_vorbis_get_info(s->ogg);
        s->kind = SRC_OGG; s->rate = (int)i.sample_rate; s->ch = i.channels;
        s->dur = stb_vorbis_stream_length_in_seconds(s->ogg);
        return 1;
    }
    if (ends_with(path, ".wav"))
    {
        FILE *f = fopen(path, "rb");
        if (!f) return 0;
        unsigned char h[12];
        if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { fclose(f); return 0; }
        int fmt_ok = 0;
        unsigned char ck[8];
        while (fread(ck, 1, 8, f) == 8)
        {
            unsigned len = ck[4] | ck[5] << 8 | ck[6] << 16 | (unsigned)ck[7] << 24;
            if (!memcmp(ck, "fmt ", 4))
            {
                unsigned char fm[16];
                if (len < 16 || fread(fm, 1, 16, f) != 16) break;
                const int format = fm[0] | fm[1] << 8, bits = fm[14] | fm[15] << 8;
                s->ch = fm[2] | fm[3] << 8;
                s->rate = (int)(fm[4] | fm[5] << 8 | fm[6] << 16 | (unsigned)fm[7] << 24);
                fmt_ok = format == 1 && bits == 16;
                fseek(f, (long)len - 16, SEEK_CUR);
            }
            else if (!memcmp(ck, "data", 4))
            {
                if (!fmt_ok) break;
                s->wav = f; s->kind = SRC_WAV; s->wav_data = ftell(f); s->wav_end = s->wav_data + (long)len;
                s->dur = s->rate && s->ch ? (double)len / (s->rate * s->ch * 2) : 0;
                return 1;
            }
            else fseek(f, (long)len + (len & 1), SEEK_CUR);
        }
        fclose(f);
        return 0;
    }
    return 0;
}
static int src_seek(Src *s, double sec)
{
    const unsigned long long fr = (unsigned long long)(sec * s->rate);
    int ok = 0;
    if (s->kind == SRC_MP3) ok = drmp3_seek_to_pcm_frame(&s->mp3, fr);
    else if (s->kind == SRC_FLAC) ok = drflac_seek_to_pcm_frame(s->flac, fr);
    else if (s->kind == SRC_OGG) ok = stb_vorbis_seek(s->ogg, (unsigned)fr);
    else if (s->kind == SRC_WAV) { long at = s->wav_data + (long)(fr * s->ch * 2); ok = at < s->wav_end && fseek(s->wav, at, SEEK_SET) == 0; }
    if (ok) s->done = fr;
    return ok;
}
/* reads up to n frames as stereo float; returns frames read (0 = end) */
static int src_read(Src *s, float *out, int n)
{
    static float tmp[8192 * 8];
    if (n > 8192) n = 8192;
    int got = 0, ch = s->ch > 0 ? s->ch : 2;
    if (s->kind == SRC_MP3) got = (int)drmp3_read_pcm_frames_f32(&s->mp3, (drmp3_uint64)n, tmp);
    else if (s->kind == SRC_FLAC) got = (int)drflac_read_pcm_frames_f32(s->flac, (drflac_uint64)n, tmp);
    else if (s->kind == SRC_OGG) got = stb_vorbis_get_samples_float_interleaved(s->ogg, ch, tmp, n * ch);
    else if (s->kind == SRC_WAV)
    {
        static int16_t w[8192 * 8];
        long left = (s->wav_end - ftell(s->wav)) / (ch * 2);
        if (left < n) n = (int)left;
        got = n > 0 ? (int)fread(w, (size_t)ch * 2, (size_t)n, s->wav) : 0;
        for (int i = 0; i < got * ch; ++i) tmp[i] = w[i] / 32768.0f;
    }
    for (int i = 0; i < got; ++i)
    {
        const float l = tmp[i * ch], r = ch > 1 ? tmp[i * ch + 1] : l;
        out[i * 2] = l;
        out[i * 2 + 1] = r;
    }
    s->done += (unsigned long long)got;
    return got;
}

/* ---- state shared by the command thread, the pad thread and the audio loop ---- */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static char g_list[256][512];
static int g_n, g_idx = -1, g_paused, g_stopped = 1, g_quit, g_vol = 100, g_pad = -1;
static double g_seek = -1;
static int g_jump; /* +1 next, -1 prev */
static char g_title[256];
static double g_pos, g_dur;

static void load_playlist(void)
{
    FILE *f = fopen(DIR_PPD "/playlist.txt", "rb");
    g_n = 0;
    if (!f) return;
    char ln[512];
    while (g_n < 256 && fgets(ln, sizeof ln, f))
    {
        ln[strcspn(ln, "\r\n")] = 0;
        if (ln[0]) { snprintf(g_list[g_n], sizeof g_list[0], "%s", ln); ++g_n; }
    }
    fclose(f);
}
static void write_state(void)
{
    FILE *f = fopen(DIR_PPD "/state.tmp", "wb");
    if (!f) return;
    pthread_mutex_lock(&g_mx);
    fprintf(f, "status=%s\ntrack=%d\ntitle=%s\npos=%.1f\ndur=%.1f\nvol=%d\npad=%d\ntime=%ld\nver=" VER "\n",
            g_stopped ? "stopped" : g_paused ? "paused" : "playing", g_idx, g_title, g_pos, g_dur, g_vol, g_pad, (long)time(NULL));
    pthread_mutex_unlock(&g_mx);
    fclose(f);
    rename(DIR_PPD "/state.tmp", DIR_PPD "/state");
}
static void handle(const char *c)
{
    plog("cmd: %s", c);
    pthread_mutex_lock(&g_mx);
    if (!strncmp(c, "play ", 5))
    {
        load_playlist();
        int i = 0;
        double at = 0;
        sscanf(c + 5, "%d %lf", &i, &at);
        g_idx = i < 0 ? 0 : i;
        g_seek = at;
        g_stopped = 0; g_paused = 0;
        g_jump = 2; /* reopen */
    }
    else if (!strcmp(c, "pause")) g_paused = 1;
    else if (!strcmp(c, "resume")) g_paused = 0;
    else if (!strcmp(c, "toggle")) g_paused = !g_paused;
    else if (!strcmp(c, "next")) g_jump = 1;
    else if (!strcmp(c, "prev")) g_jump = -1;
    else if (!strcmp(c, "stop")) g_stopped = 1;
    else if (!strncmp(c, "track ", 6)) { /* v1.005: the app changed track - notify, keep playlist in sync (pre-warm) */
        const char *t = strchr(c + 6, ' '); if (t) ++t; else t = c + 6;
        char msg[256]; snprintf(msg, sizeof msg, "PS Play \xE2\x99\xAA Now playing\n%s", t); notify(msg); load_playlist();
    }
    else if (!strncmp(c, "vol ", 4)) { int nv = atoi(c + 4); if (nv < 0) nv = 0; if (nv > 100) nv = 100;
        if (nv != g_vol) { char m[64]; snprintf(m, sizeof m, "PS Play \xC2\xB7 Volume %d%%", nv); notify(m); } /* v1.005: notify on a stable volume change */
        g_vol = nv; }
    else if (!strcmp(c, "quit")) g_quit = 1;
    pthread_mutex_unlock(&g_mx);
}
static void *cmd_thread(void *arg)
{
    (void)arg;
    long last_state = 0;
    while (!g_quit)
    {
        FILE *f = fopen(DIR_PPD "/cmd", "rb");
        if (f)
        {
            char ln[600];
            while (fgets(ln, sizeof ln, f)) { ln[strcspn(ln, "\r\n")] = 0; if (ln[0]) handle(ln); }
            fclose(f);
            unlink(DIR_PPD "/cmd");
        }
        struct timeval tv;
        gettimeofday(&tv, NULL);
        const long now = tv.tv_sec * 1000L + tv.tv_usec / 1000;
        if (now - last_state > 500) { write_state(); last_state = now; }
        usleep(100000);
    }
    return NULL;
}
/* L3+R3 held: 1 s pause/resume, 3 s stop (buttons word at offset 0 of the pad data; L3 0x2, R3 0x4) */
static void *pad_thread(void *arg)
{
    (void)arg;
    int user = -1;
    sceUserServiceGetForegroundUser(&user);
    scePadInit();
    const int h = scePadOpen(user, 0, 0, NULL);
    pthread_mutex_lock(&g_mx); g_pad = h; pthread_mutex_unlock(&g_mx);
    plog("pad: user %d, handle %d%s", user, h, h < 0 ? " - combos unavailable (the game keeps the pad); use PS Play" : "");
    if (h < 0) return NULL;
    unsigned char data[256];
    long held_since = 0;
    int fired = 0;
    while (!g_quit)
    {
        memset(data, 0, sizeof data);
        if (scePadReadState(h, data) == 0)
        {
            unsigned buttons;
            memcpy(&buttons, data, 4);
            const int both = (buttons & 0x6) == 0x6;
            struct timeval tv;
            gettimeofday(&tv, NULL);
            const long now = tv.tv_sec * 1000L + tv.tv_usec / 1000;
            if (both && !held_since) { held_since = now; fired = 0; }
            if (!both)
            {
                if (held_since && fired == 0 && now - held_since >= 1000) { handle("toggle"); notify(g_paused ? "PS Play: music paused (L3+R3)" : "PS Play: music playing (L3+R3)"); }
                held_since = 0;
            }
            else if (fired == 0 && now - held_since >= 3000) { fired = 1; handle("stop"); notify("PS Play: music stopped (L3+R3 held)"); }
        }
        usleep(33000);
    }
    return NULL;
}

int main(void)
{
    /* v1.005: an emergency breadcrumb written at the VERY first instruction, before anything that could fault. If the
     * service dies early (no ppd.log appeared on the console), this file proves whether main was even reached. */
    mkdir("/data/ps_play", 0777);
    { FILE *m = fopen("/data/ps_play/ppd_boot.txt", "w"); if (m) { fprintf(m, "ppd main reached, pid %d\n", getpid()); fclose(m); } }
    sceKernelSetProcessName("psplay-ppd");
    mkdir("/data/ps_play/logs", 0777);
    mkdir(DIR_PPD, 0777);
    plog("=== ppd main entered (pid %d) ===", getpid()); // v1.005: the very first line, to prove the ELF loaded at all
    notify("PS Play: music service launching"); // v1.005: a toast the instant it starts, before anything can fail
    const int lock = open(DIR_PPD "/lock", O_CREAT | O_RDWR, 0666);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) { plog("another ppd is running - this copy exits"); return 0; }
    plog("ppd " VER " started (pid %d)", getpid());
    /* v1.005: elevate (debug authid + full caps + uid 0) so sceAudioOut can open the system audio bus in the
     * background, exactly like the other payloads do. Without this the open failed and ppd exited immediately. */
    {
        uint8_t caps[16];
        memset(caps, 0xFF, sizeof caps);
        int a_rc = kernel_set_ucred_authid(getpid(), 0x4800000000010003ULL);
        int c_rc = kernel_set_ucred_caps(getpid(), caps);
        kernel_set_ucred_uid(getpid(), 0);
        plog("elevated: uid=%d authid rc=%d caps rc=%d", (int)getuid(), a_rc, c_rc);
    }
    sceUserServiceInitialize(NULL);
    sceAudioOutInit();
    int fuser = -1;
    sceUserServiceGetForegroundUser(&fuser);
    /* v1.005: try the foreground user first (works without special perms), then the system bus as a fallback. The old
     * order (system 255 first) failed on an unprivileged process and often never recovered. */
    /* v1.005: the MAIN audio port (type 0) is taken back by the ShellUI when PS Play closes, so the music stopped. The
     * BGM port (type 1) is meant for background music that plays OVER the system and other apps - try it first, then
     * fall back to MAIN. (types: 0 MAIN, 1 BGM, 2 VOICE, 3 PERSONAL.) */
    int ao = sceAudioOutOpen(fuser, 1 /* BGM */, 0, 256, 48000, 1 /* S16 stereo */);
    if (ao < 0) ao = sceAudioOutOpen(255 /* system */, 1, 0, 256, 48000, 1);
    if (ao < 0) ao = sceAudioOutOpen(fuser, 0 /* MAIN fallback */, 0, 256, 48000, 1);
    if (ao < 0) ao = sceAudioOutOpen(255, 0, 0, 256, 48000, 1);
    plog("audio out: %d (foreground user %d)", ao, fuser);
    if (0) { int u = -1; sceUserServiceGetForegroundUser(&u); ao = sceAudioOutOpen(u, 0, 0, 256, 48000, 1); plog("audio out as user %d", u); }
    plog("audio out: %d", ao);
    if (ao < 0) { notify("PS Play: background music could not open the audio output"); plog("FATAL: audio open failed (%d)", ao); return 1; }
    pthread_t tc, tp;
    pthread_create(&tc, NULL, cmd_thread, NULL);
    pthread_create(&tp, NULL, pad_thread, NULL);
    notify("PS Play: music keeps playing - L3+R3 (1 s) pause, (3 s) stop");

    static float buf[8192 * 2], res[512 * 2];
    static int16_t out[256 * 2];
    Src src;
    memset(&src, 0, sizeof src);
    int have = 0, cur = -1;
    double rpos = 0; /* read position in the source buffer (frames, fractional) */
    int avail = 0, idle_ms = 0;
    while (!g_quit)
    {
        pthread_mutex_lock(&g_mx);
        const int stopped = g_stopped, paused = g_paused, jump = g_jump, idx = g_idx, vol = g_vol;
        const double seek = g_seek;
        g_jump = 0; g_seek = -1;
        pthread_mutex_unlock(&g_mx);
        if (stopped)
        {
            if (src.kind) { src_close(&src); have = 0; }
            usleep(50000);
            if ((idle_ms += 50) > 30 * 60 * 1000) break; /* half an hour stopped: the service leaves */
            continue;
        }
        idle_ms = 0;
        if (jump || !src.kind || cur != idx)
        {
            int ni = jump == 1 ? idx + 1 : jump == -1 ? idx - 1 : idx;
            if (ni < 0) ni = 0;
            if (ni >= g_n) { pthread_mutex_lock(&g_mx); g_stopped = 1; pthread_mutex_unlock(&g_mx); continue; }
            src_close(&src);
            if (!src_open(&src, g_list[ni]))
            {
                plog("cannot open %s - skipped", g_list[ni]);
                pthread_mutex_lock(&g_mx); g_idx = ni + 1; pthread_mutex_unlock(&g_mx);
                cur = -1;
                continue;
            }
            if (seek > 0) src_seek(&src, seek);
            cur = ni;
            pthread_mutex_lock(&g_mx);
            g_idx = ni;
            const char *nm = strrchr(g_list[ni], '/');
            snprintf(g_title, sizeof g_title, "%s", nm ? nm + 1 : g_list[ni]);
            g_dur = src.dur;
            pthread_mutex_unlock(&g_mx);
            plog("playing %d: %s (%d Hz, %d ch, %.0f s)", ni, g_list[ni], src.rate, src.ch, src.dur);
            have = 1; avail = 0; rpos = 0;
        }
        if (paused) { memset(out, 0, sizeof out); sceAudioOutOutput(ao, out); continue; }
        /* 256 output frames at 48 kHz from the source rate (linear interpolation) */
        const double step = (double)src.rate / 48000.0;
        for (int i = 0; i < 256; ++i)
        {
            while ((int)rpos + 1 >= avail)
            {
                int keep = avail > 0 ? 1 : 0;
                if (keep) { buf[0] = buf[(avail - 1) * 2]; buf[1] = buf[(avail - 1) * 2 + 1]; rpos -= (avail - 1); }
                const int got = src_read(&src, buf + keep * 2, 4096);
                if (got <= 0) { avail = 0; break; }
                avail = got + keep;
            }
            if (avail == 0) break;
            const int k = (int)rpos;
            const float f = (float)(rpos - k);
            res[i * 2] = buf[k * 2] + (buf[(k + 1) * 2] - buf[k * 2]) * f;
            res[i * 2 + 1] = buf[k * 2 + 1] + (buf[(k + 1) * 2 + 1] - buf[k * 2 + 1]) * f;
            rpos += step;
        }
        if (avail == 0) { pthread_mutex_lock(&g_mx); g_jump = 1; pthread_mutex_unlock(&g_mx); continue; } /* track ended: next */
        const float g = vol / 100.0f;
        for (int i = 0; i < 512; ++i)
        {
            float v = res[i] * g * 32767.0f;
            out[i] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
        }
        sceAudioOutOutput(ao, out);
        pthread_mutex_lock(&g_mx);
        g_pos = src.rate ? (double)src.done / src.rate : 0;
        pthread_mutex_unlock(&g_mx);
    }
    (void)have;
    g_quit = 1;
    sceAudioOutClose(ao);
    src_close(&src);
    plog("ppd stopped");
    unlink(DIR_PPD "/state");
    return 0;
}
