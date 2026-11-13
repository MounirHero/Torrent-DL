/* PS Play <-> NetSurf (framebuffer frontend, patched gui.c). NetSurf runs on its own thread: netsurf_fb_main(argc, argv)
 * (gui.c's main) does not return while the browser is open. Everything else here may be called from any thread. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
enum { PSNS_GO = 1, PSNS_BACK, PSNS_FORWARD, PSNS_RELOAD, PSNS_STOP, PSNS_TEXT, PSNS_ENTER, PSNS_BACKSPACE,
       PSNS_ZOOM_IN, PSNS_ZOOM_OUT, PSNS_ZOOM_RESET, PSNS_HOME }; /* v9.27: zoom, home */
int netsurf_fb_main(int argc, char **argv);
/* queue a command for the NetSurf thread (arg: URL for PSNS_GO, UTF-8 text for PSNS_TEXT) */
void psplay_ns_command(int cmd, const char *arg);
/* the page's current URL ("" before the first page); returns its length */
int psplay_ns_url(char *buf, int size);
/* 0 not started, 1 running (a browser window exists), 2 stopped by an error (psplay_ns_error says why) */
int psplay_ns_state(void);
const char *psplay_ns_error(void);
/* called on the NetSurf thread when a page starts a download: PS Play's downloader takes it (NetSurf's own is cancelled) */
void psplay_ns_set_download_cb(void (*cb)(const char *url, const char *filename));
/* v9.27: what PS Play's own browser bars show; top/bottom/right = NetSurf's toolbar height, status row and scroll bar
 * width inside the surface (PS Play shows only the page area between them) */
struct psplay_ns_info { char title[256]; char status[256]; int loading, can_back, can_fwd, top, bottom, right; float scale;
                        int caret, caret_seq; /* v9.31: caret in a page text field; +1 at every placement */ };
void psplay_ns_get_info(struct psplay_ns_info *out);
#ifdef __cplusplus
}
#endif

