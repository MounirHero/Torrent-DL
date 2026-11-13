// ppairplay.elf - AirPlay receiver for PS Play (GPL-3.0-or-later; the UxPlay library it uses is GPL/LGPL).
// It is a SEPARATE program: PS Play (which stays non-GPL) starts it through elfldr when the DLNA page begins its SSDP
// scan, exactly as it starts ppadb. It advertises an AirPlay / RAOP receiver over Bonjour (mDNS) so iPhone, iPad and Mac
// show "PS5 (PS Play)" in Screen Mirroring and the AirPlay button, pairs with a PIN shown on the TV, and forwards the
// decrypted H.264 mirror stream to PS Play on 127.0.0.1:2151 (video) and the PIN / state on :2152. PS Play already has
// the decoder and the full-screen view, and shows the PIN.
//
// This file is the receiver glue around UxPlay's raop/dnssd/pairing/playfair. The heavy protocol code lives in
// uxplay_lib/ (vendored unchanged). Build with tools/ppairplay/build.sh once libplist and libcrypto are in the SDK; the
// script says what it needs. Everything below is plain C + sockets so it also builds and runs on a PC for testing.
#include <stdio.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <signal.h>

#include "logger.h"
#include "raop.h"
#include "dnssd.h"
#include "stream.h"
#include <stdint.h>

#define PP_VIDEO_PORT 2151   /* H.264 (Annex B) to PS Play */
#define PP_STATE_PORT 2152   /* lines: PIN <code> / CONNECTED <name> / BYE */
#define PP_AUDIO_PORT 2154   /* PCM s16le 48 kHz stereo to PS Play (decoded here) */

static raop_t *g_raop = NULL;
static dnssd_t *g_dnssd = NULL;
static volatile int g_run = 1;

// ---- the link to PS Play: ppairplay LISTENS for video (PS Play's ffmpeg connects and reads raw Annex-B H.264, exactly as
// it reads Android Link's mirror on :2141); the state line is a client connection PS Play accepts.
static int g_video_srv = -1, g_video_fd = -1, g_state_fd = -1, g_audio_fd = -1;
static pthread_mutex_t g_fd_mx = PTHREAD_MUTEX_INITIALIZER;
static int listen_lo(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, 1) != 0) { close(s); return -1; }
    return s;
}
static int dial(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr *)&a, sizeof a) != 0) { close(s); return -1; }
    return s;
}
static void send_video(const uint8_t *data, int len) {
    pthread_mutex_lock(&g_fd_mx);
    if (g_video_srv < 0) g_video_srv = listen_lo(PP_VIDEO_PORT);
    if (g_video_fd < 0 && g_video_srv >= 0) {
        /* wait (briefly) for PS Play to connect its reader when the first frame arrives */
        fd_set set; FD_ZERO(&set); FD_SET(g_video_srv, &set);
        struct timeval tv = {2, 0};
        if (select(g_video_srv + 1, &set, NULL, NULL, &tv) > 0) g_video_fd = accept(g_video_srv, NULL, NULL);
    }
    if (g_video_fd >= 0) {
        /* raw Annex-B, no length prefix: ffmpeg's h264 demuxer finds the start codes */
        if (send(g_video_fd, data, len, MSG_NOSIGNAL) != len) { close(g_video_fd); g_video_fd = -1; }
    }
    pthread_mutex_unlock(&g_fd_mx);
}
#include <libavcodec/avcodec.h>

/* b100: the name on the network from PS Play's Settings (/data/ps_play/config/net_name.txt), else "PS5 (PS Play)" */
static void pp_load_net_name(char *dst, size_t cap)
{
    snprintf(dst, cap, "%s", "PS5 (PS Play)");
    FILE *f = fopen("/data/ps_play/config/net_name.txt", "rb");
    if (!f) return;
    char b[128] = {0};
    if (fgets(b, sizeof b, f)) {
        size_t n = 0;
        for (const char *p = b; *p && n + 1 < cap && n < 40; ++p)
            if ((unsigned char)*p >= 32 && *p != '<' && *p != '>' && *p != '&' && *p != '"') dst[n++] = *p;
        while (n > 0 && dst[n - 1] == ' ') --n;
        if (n > 0) dst[n] = 0; else snprintf(dst, cap, "%s", "PS5 (PS Play)");
    }
    fclose(f);
}
static AVCodecContext *g_adec = NULL;
static int g_adec_ct = -1;
static void audio_close(void) { if (g_adec) { avcodec_free_context(&g_adec); g_adec = NULL; } g_adec_ct = -1; }
/* open the right decoder for the AirPlay compression type: ct=8 AAC-ELD, ct=2 ALAC */
static int audio_open(unsigned char ct) {
    if (g_adec && g_adec_ct == ct) return 1;
    audio_close();
    const AVCodec *dec = NULL;
    if (ct == 8) dec = avcodec_find_decoder(AV_CODEC_ID_AAC_LATM);   /* AAC-ELD; LATM/raw both tried below */
    if (!dec && ct == 8) dec = avcodec_find_decoder(AV_CODEC_ID_AAC);
    if (ct == 2) dec = avcodec_find_decoder(AV_CODEC_ID_ALAC);
    if (!dec) { fprintf(stderr, "ppcast: no decoder for audio ct=%d\n", ct); return 0; }
    g_adec = avcodec_alloc_context3(dec);
    if (!g_adec) return 0;
    g_adec->sample_rate = 44100;
    g_adec->ch_layout.order = AV_CHANNEL_ORDER_NATIVE;
    g_adec->ch_layout.nb_channels = 2;
    g_adec->ch_layout.u.mask = AV_CH_LAYOUT_STEREO;
    if (avcodec_open2(g_adec, dec, NULL) < 0) { audio_close(); return 0; }
    g_adec_ct = ct;
    return 1;
}
static void pcm_send(const int16_t *pcm, int frames) {
    pthread_mutex_lock(&g_fd_mx);
    if (g_audio_fd < 0) g_audio_fd = dial(PP_AUDIO_PORT);
    if (g_audio_fd >= 0) {
        int bytes = frames * 2 * (int)sizeof(int16_t);
        if (send(g_audio_fd, pcm, bytes, MSG_NOSIGNAL) != bytes) { close(g_audio_fd); g_audio_fd = -1; }
    }
    pthread_mutex_unlock(&g_fd_mx);
}
/* decode one compressed AirPlay audio packet (data/len, type ct) to PCM s16 stereo and forward it to PS Play */
static void audio_decode_send(const unsigned char *data, int len, unsigned char ct) {
    if (!audio_open(ct)) return;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frm = av_frame_alloc();
    pkt->data = (uint8_t *)data;
    pkt->size = len;
    if (avcodec_send_packet(g_adec, pkt) == 0) {
        while (avcodec_receive_frame(g_adec, frm) == 0) {
            int n = frm->nb_samples;
            static int16_t out[8192 * 2];
            if (n > 8192) n = 8192;
            /* interleave to s16 stereo regardless of the decoder's sample format */
            for (int i = 0; i < n; i++)
                for (int c = 0; c < 2; c++) {
                    int ch = frm->ch_layout.nb_channels > c ? c : 0;
                    int16_t v = 0;
                    if (frm->format == AV_SAMPLE_FMT_S16) v = ((int16_t *)frm->data[0])[i * frm->ch_layout.nb_channels + ch];
                    else if (frm->format == AV_SAMPLE_FMT_S16P) v = ((int16_t *)frm->data[ch])[i];
                    else if (frm->format == AV_SAMPLE_FMT_FLTP) { float f = ((float *)frm->data[ch])[i]; v = (int16_t)(f * 32767.0f); }
                    else if (frm->format == AV_SAMPLE_FMT_FLT) { float f = ((float *)frm->data[0])[i * frm->ch_layout.nb_channels + ch]; v = (int16_t)(f * 32767.0f); }
                    out[i * 2 + c] = v;
                }
            pcm_send(out, n);
        }
    }
    av_frame_free(&frm);
    av_packet_free(&pkt);
}
static void send_state(const char *line) {
    pthread_mutex_lock(&g_fd_mx);
    if (g_state_fd < 0) g_state_fd = dial(PP_STATE_PORT);
    if (g_state_fd >= 0 && send(g_state_fd, line, strlen(line), MSG_NOSIGNAL) < 0) { close(g_state_fd); g_state_fd = -1; }
    pthread_mutex_unlock(&g_fd_mx);
}

// ---- UxPlay callbacks (only the ones the mirror needs; audio comes later)
static void cb_conn_init(void *cls) { (void)cls; }
static void cb_conn_destroy(void *cls) { (void)cls; send_state("BYE\n"); }
static void cb_display_pin(void *cls, char *pin) { (void)cls; char b[64]; snprintf(b, sizeof b, "PIN %s\n", pin); send_state(b); }
static void cb_report_client_request(void *cls, char *deviceid, char *model, char *name, bool *admit) {
    (void)cls; (void)deviceid; (void)model;
    char b[160]; snprintf(b, sizeof b, "CONNECTED %s\n", name ? name : "Apple device"); send_state(b);
    if (admit) *admit = true;   /* the PIN pairing is the gate */
}
static int cb_video_set_codec(void *cls, video_codec_t codec) { (void)cls; send_state(codec == VIDEO_CODEC_H265 ? "CODEC h265\n" : "CODEC h264\n"); return 0; }
static void cb_video_process(void *cls, raop_ntp_t *ntp, video_decode_struct *data) {
    (void)cls; (void)ntp;
    if (data && data->data && data->data_len > 0) send_video(data->data, data->data_len);
}
static void cb_video_flush(void *cls) { (void)cls; send_state("FLUSH\n"); }

static void cb_audio_process(void *cls, raop_ntp_t *ntp, audio_decode_struct *data) {
    (void)cls; (void)ntp;
    if (data && data->data && data->data_len > 0) audio_decode_send(data->data, data->data_len, data->ct);
}
static void cb_audio_flush(void *cls) { (void)cls; }
static double cb_audio_set_client_volume(void *cls) { (void)cls; return 0.0; }
/* b49: EVERY callback UxPlay may call is set (b47/b48 left most NULL: UxPlay calls several without a check - the first
   iPhone request crashed the bridge, "AirPlay does not start"); the start sequence is MirrorPSX's, which works on PS5:
   a MAC-style device id + a pairing key file, the AirPlay feature bits, width/height/fps/pin, OS-chosen media ports */
static void cb_nop(void *cls) { (void)cls; }
static void cb_conn_reset(void *cls, int reason) { (void)cls; fprintf(stderr, "ppairplay: connection reset (%d)\n", reason); send_state("BYE\n"); }
static void cb_video_reset(void *cls, reset_type_t t) { (void)cls; (void)t; }
static void cb_audio_set_volume(void *cls, float v) { (void)cls; (void)v; }
static void cb_audio_meta(void *cls, const void *b, int n) { (void)cls; (void)b; (void)n; }
static void cb_audio_rc(void *cls, const char *a, const char *b) { (void)cls; (void)a; (void)b; }
static void cb_audio_progress(void *cls, uint32_t *a, uint32_t *b, uint32_t *c) { (void)cls; (void)a; (void)b; (void)c; }
static void cb_audio_get_format(void *cls, unsigned char *ct, unsigned short *spf, bool *us, bool *im, uint64_t *af) { (void)cls; (void)ct; (void)spf; (void)us; (void)im; (void)af; }
static void cb_video_report_size(void *cls, float *a, float *b, float *c, float *d) { (void)cls; (void)a; (void)b; (void)c; (void)d; }
static void cb_mirror_running(void *cls, bool on) { (void)cls; fprintf(stderr, "ppairplay: mirror %s\n", on ? "running" : "stopped"); }
static void cb_register_client(void *cls, const char *id, const char *pk, const char *name) { (void)cls; (void)pk; fprintf(stderr, "ppairplay: paired %s (%s)\n", name ? name : "?", id ? id : "?"); send_state("PAIRED\n"); }
static bool cb_check_register(void *cls, const char *pk) { (void)cls; (void)pk; return false; }   /* ask for the PIN again (no store) */
static const char *cb_passwd(void *cls, int *len) { (void)cls; *len = 0; return NULL; }
static void cb_export_dacp(void *cls, const char *a, const char *b) { (void)cls; (void)a; (void)b; }
static void cb_on_play(void *cls, const char *loc, const float pos) { (void)cls; (void)pos; fprintf(stderr, "ppairplay: HLS play %s (not handled)\n", loc ? loc : "?"); }
static void cb_on_scrub(void *cls, const float p) { (void)cls; (void)p; }
static void cb_on_rate(void *cls, const float r) { (void)cls; (void)r; }
static void cb_on_pbinfo(void *cls, playback_info_t *pi) { (void)cls; (void)pi; }
static float cb_on_plremove(void *cls) { (void)cls; return 0.0f; }
static void cb_custom_profile(void *cls, const char **p) { (void)cls; if (p) *p = NULL; }
static raop_callbacks_t make_callbacks(void) {
    raop_callbacks_t cb; memset(&cb, 0, sizeof cb);
    cb.conn_init = cb_conn_init;
    cb.conn_destroy = cb_conn_destroy;
    cb.conn_reset = cb_conn_reset;
    cb.conn_feedback = cb_nop;
    cb.video_reset = cb_video_reset;
    cb.video_pause = cb_nop;
    cb.video_resume = cb_nop;
    cb.display_pin = cb_display_pin;
    cb.report_client_request = cb_report_client_request;
    cb.video_set_codec = cb_video_set_codec;
    cb.video_process = cb_video_process;
    cb.video_flush = cb_video_flush;
    cb.video_report_size = cb_video_report_size;
    cb.mirror_video_running = cb_mirror_running;
    cb.audio_process = cb_audio_process;
    cb.audio_flush = cb_audio_flush;
    cb.audio_set_client_volume = cb_audio_set_client_volume;
    cb.audio_set_volume = cb_audio_set_volume;
    cb.audio_set_metadata = cb_audio_meta;
    cb.audio_set_coverart = cb_audio_meta;
    cb.audio_stop_coverart_rendering = cb_nop;
    cb.audio_remote_control_id = cb_audio_rc;
    cb.audio_set_progress = cb_audio_progress;
    cb.audio_get_format = cb_audio_get_format;
    cb.register_client = cb_register_client;
    cb.check_register = cb_check_register;
    cb.passwd = cb_passwd;
    cb.export_dacp = cb_export_dacp;
    cb.on_video_play = cb_on_play;
    cb.on_video_scrub = cb_on_scrub;
    cb.on_video_rate = cb_on_rate;
    cb.on_video_stop = cb_nop;
    cb.on_video_acquire_playback_info = cb_on_pbinfo;
    cb.on_video_playlist_remove = cb_on_plremove;
    cb.get_custom_profile = cb_custom_profile;
    return cb;
}
static void cb_log(void *cls, int level, const char *msg) { (void)cls; (void)level; if (msg) fprintf(stderr, "[uxplay] %s\n", msg); }

int airplay_run(volatile int *run) {
    raop_callbacks_t cb = make_callbacks();
    g_raop = raop_init(&cb);
    if (!g_raop) { fprintf(stderr, "ppairplay: raop_init failed\n"); send_state("ERROR raop_init\n"); return 1; }
    raop_set_log_level(g_raop, LOGGER_INFO);
    raop_set_log_callback(g_raop, cb_log, NULL);
    /* a stable, locally administered identity and a persistent pairing key (UxPlay keeps it) */
    const char *identity = "02:50:53:50:4C:59";
    const unsigned char mac[6] = {0x02, 0x50, 0x53, 0x50, 0x4c, 0x59};
    mkdir("/data/ps_play/config", 0777);
    if (raop_init2(g_raop, 0, identity, "/data/ps_play/config/airplay_pairing.key") != 0) {
        fprintf(stderr, "ppairplay: raop_init2 (pairing key) failed\n"); send_state("ERROR keys\n"); raop_destroy(g_raop); g_raop = NULL; return 1;
    }
    int error = 0;
    static char apname[64];
    pp_load_net_name(apname, sizeof apname);   /* b100: the name from PS Play's Settings */
    g_dnssd = dnssd_init(apname, (int)strlen(apname), (const char *)mac, 6, 1, &error);
    if (!g_dnssd || error) { fprintf(stderr, "ppairplay: dnssd_init failed (%d)\n", error); send_state("ERROR mdns\n"); raop_destroy(g_raop); g_raop = NULL; return 1; }
    dnssd_set_airplay_features(g_dnssd, 0, 0);
    dnssd_set_airplay_features(g_dnssd, 4, 0);
    dnssd_set_airplay_features(g_dnssd, 42, 0);
    raop_set_dnssd(g_raop, g_dnssd);
    raop_set_plist(g_raop, "width", 1920);
    raop_set_plist(g_raop, "height", 1080);
    raop_set_plist(g_raop, "maxFPS", 60);
    raop_set_plist(g_raop, "pin", 1);   /* the TV shows a PIN the phone types */
    unsigned short tcp[2] = {0, 0}, udp[3] = {0, 0, 0};
    raop_set_tcp_ports(g_raop, tcp);
    raop_set_udp_ports(g_raop, udp);
    unsigned short port = 0;
    if (raop_start_httpd(g_raop, &port) < 0) { fprintf(stderr, "ppairplay: raop_start_httpd failed\n"); send_state("ERROR httpd\n"); return 1; }
    raop_set_port(g_raop, port);
    const int r1 = dnssd_register_raop(g_dnssd, port);
    const int r2 = r1 == 0 ? dnssd_register_airplay(g_dnssd, port) : 0;
    if (r1 || r2) { fprintf(stderr, "ppairplay: mDNS registration failed: RAOP=%d AirPlay=%d\n", r1, r2); send_state("ERROR announce\n"); return 1; }
    send_state("READY\n");
    fprintf(stderr, "ppairplay: advertising \"%s\" on RAOP/AirPlay port %u\n", apname, port);

    while (run ? *run : g_run) usleep(200 * 1000);

    dnssd_unregister_raop(g_dnssd);
    dnssd_unregister_airplay(g_dnssd);
    raop_destroy(g_raop);
    dnssd_destroy(g_dnssd);
    return 0;
}
