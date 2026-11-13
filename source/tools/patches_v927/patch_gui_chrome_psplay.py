#!/usr/bin/env python3
"""v9.27: NetSurf framebuffer gui.c (already patched by patch_gui_psplay.py) for PS Play's own Chrome-like browser
front end. Exposes to PS Play: page title, status text, loading (throbber), back/forward available, zoom, and the
page area inside NetSurf's surface (toolbar height, furniture width) so PS Play can show only the page and draw its own
bars. New commands: zoom in/out/reset, home. Usage: patch_gui_chrome_psplay.py <gui.c> <header copies...>"""
import sys, io
gui = sys.argv[1]
HEADER = r'''/* PS Play <-> NetSurf (framebuffer frontend, patched gui.c). NetSurf runs on its own thread: netsurf_fb_main(argc, argv)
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
struct psplay_ns_info { char title[256]; char status[256]; int loading, can_back, can_fwd, top, bottom, right; float scale; };
void psplay_ns_get_info(struct psplay_ns_info *out);
#ifdef __cplusplus
}
#endif
'''
for h in sys.argv[2:]:
    io.open(h, 'w', encoding='utf-8').write(HEADER)
s = io.open(gui, encoding='utf-8').read()
def rep(old, new, n=1):
    global s
    assert s.count(old) == n, ('not found', old[:70], s.count(old))
    s = s.replace(old, new)
if 'psplay_ns_get_info' in s:
    print('gui.c: chrome glue already there'); sys.exit(0)
rep('int psplay_ns_state(void) { return psns_state; }', '''int psplay_ns_state(void) { return psns_state; }
static struct psplay_ns_info psns_info = { "", "", 0, 0, 0, 0, 0, 0, 1.0f }; /* v9.27: guarded by psns_mu */
void psplay_ns_get_info(struct psplay_ns_info *out)
{
	pthread_mutex_lock(&psns_mu);
	*out = psns_info;
	pthread_mutex_unlock(&psns_mu);
}''')
rep('''static void psplay_ns_poll(void)
{
	for (;;) {''', '''static void psplay_ns_poll(void)
{
	if (psns_bw != NULL) { /* v9.27: title, history and zoom for PS Play's bars */
		const char *t = browser_window_get_title(psns_bw);
		pthread_mutex_lock(&psns_mu);
		snprintf(psns_info.title, sizeof psns_info.title, "%s", t ? t : "");
		psns_info.can_back = browser_window_back_available(psns_bw);
		psns_info.can_fwd = browser_window_forward_available(psns_bw);
		psns_info.scale = browser_window_get_scale(psns_bw);
		pthread_mutex_unlock(&psns_mu);
	}
	for (;;) {''')
rep('''			} else if (cmd == PSNS_STOP) {
				browser_window_stop(bw);''', '''			} else if (cmd == PSNS_STOP) {
				browser_window_stop(bw);
			} else if (cmd == PSNS_ZOOM_IN || cmd == PSNS_ZOOM_OUT) { /* v9.27 */
				float sc = browser_window_get_scale(bw) * (cmd == PSNS_ZOOM_IN ? 1.15f : 1.0f / 1.15f);
				if (sc < 0.5f) sc = 0.5f;
				if (sc > 4.0f) sc = 4.0f;
				browser_window_set_scale(bw, sc, true);
			} else if (cmd == PSNS_ZOOM_RESET) {
				browser_window_set_scale(bw, (float)nsoption_int(scale) / 100.0f, true);
			} else if (cmd == PSNS_HOME) {
				nsurl *u;
				if (nsurl_create(nsoption_charp(homepage_url), &u) == NSERROR_OK) {
					browser_window_navigate(bw, u, NULL, BW_NAVIGATE_HISTORY, NULL, NULL, NULL);
					nsurl_unref(u);
				}''')
rep('''gui_window_set_status(struct gui_window *g, const char *text)
{
	fbtk_set_text(g->status, text);''', '''gui_window_set_status(struct gui_window *g, const char *text)
{
	fbtk_set_text(g->status, text);
	pthread_mutex_lock(&psns_mu); /* v9.27 */
	snprintf(psns_info.status, sizeof psns_info.status, "%s", text ? text : "");
	pthread_mutex_unlock(&psns_mu);''')
rep('''		gui_window_start_throbber(gw);''', '''		gui_window_start_throbber(gw);
		psns_info.loading = 1; /* v9.27 */''')
rep('''		gui_window_stop_throbber(gw);''', '''		gui_window_stop_throbber(gw);
		psns_info.loading = 0; /* v9.27 */''')
rep('''create_browser_widget(struct gui_window *gw, int toolbar_height, int furniture_width)
{''', '''create_browser_widget(struct gui_window *gw, int toolbar_height, int furniture_width)
{
	psns_info.top = toolbar_height; /* v9.27: the page area for PS Play */
	psns_info.bottom = furniture_width;
	psns_info.right = furniture_width;''')
io.open(gui, 'w', encoding='utf-8').write(s)
print('gui.c: chrome glue added')
