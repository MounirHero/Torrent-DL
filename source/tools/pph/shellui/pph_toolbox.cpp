/* PPH — Toolbox: Settings page, Home shortcut, Settings icon redirect
 * GPL-3.0-or-later (hook mechanism derived from OnionHEN by LightningMods)
 *
 * Three injection points in SceShellUI:
 *
 * 1. GetManifestResourceStream → intercepts debug_settings.xml → replaces it
 *    with our own page built via ps5ui::Page (identical API to OnionHEN).
 *
 * 2. CxmlUri → intercepts "icon_setting" asset path → redirects to our PS Play
 *    icon at /system_ex/vsh_asset/psplay.png (installed at daemon start).
 *
 * 3. Home top-nav React bundle → patched with find_and_replace to add a
 *    PS Play button that fires link "PSPlay?NavUI=1".
 *    The patch targets fw 4.00's minified bundle signature.
 *    uri_boot_hook → "PSPlay?NavUI=1" → GoToURI(debug_settings_uri) so the
 *    toolbox opens from the Home button press.
 *
 * 4. GetData_hook (in pph_shellui.cpp) → adds button hints bar to the panel.
 */
#include "pph_types.h"
#include "ps5_settings_ui.hpp"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <unistd.h>
#include <sys/stat.h>
#include <ps5/klog.h>
#include <fcntl.h>

extern "C" void pph_flog(const char *tag, const char *fmt, ...); /* pph_shellui.cpp, v10.01 */
#define TLOG(fmt,...) pph_flog("pph-toolbox", fmt, ##__VA_ARGS__)

/* ── Icon installed at daemon startup ────────────────────────────────────────
 * /system_ex/ is writable with root (kstuff). We copy our PNG there once
 * so SceShellUI can load it as a vsh_asset for both the Home button and
 * the Settings icon redirect. Source: /data/ps_play/pph/psplay.png
 * (PS Play copies it there from app0/assets on first launch if missing). */
static constexpr const char *kPPhIconDst = "/system_ex/vsh_asset/psplay.png";
static constexpr const char *kPPhIconSrc = "/data/ps_play/pph/psplay.png";

bool pph_install_icon(void)
{
    struct stat st{};
    if (stat(kPPhIconDst, &st) == 0 && st.st_size > 100) return true; /* already there */
    /* Try sources in order */
    const char *const srcs[] = {
        kPPhIconSrc,
        "/data/ps_play/appassets/assets/psplay-logo.png",
        "/data/homebrew/PSPL47000/assets/psplay-logo.png",
        "/app0/assets/psplay-logo.png",
        nullptr
    };
    for (int i = 0; srcs[i]; ++i)
    {
        if (stat(srcs[i], &st) != 0 || st.st_size < 100) continue;
        /* copy */
        int in = open(srcs[i], O_RDONLY);
        if (in < 0) continue;
        int out = open(kPPhIconDst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out < 0) { close(in); continue; }
        char buf[65536]; ssize_t n;
        bool ok = true;
        while ((n = read(in, buf, sizeof buf)) > 0) if (write(out, buf, (size_t)n) != n) { ok = false; break; }
        close(in); close(out);
        if (ok) { TLOG("icon installed from %s -> %s", srcs[i], kPPhIconDst); return true; }
    }
    TLOG("icon install failed - Settings/Home button will use system default");
    return false;
}

/* ── Mono function pointers (resolved by pph_mono.cpp) ──────────────────── */
extern MonoObject *Root_Domain;
extern MonoObject *(*mono_get_root_domain)();
extern void *(*mono_compile_method)(void *);
/* MemoryStream helpers (same as OnionHEN manifest hook) */
extern "C" {
    int sceKernelDlsym(int handle, const char *name, void **addr);
    int sceKernelLoadStartModule(const char *, size_t, const void *, unsigned, void *, int *);
}

/* Simple MonoString helpers so we don't need the full Mono header */
typedef void *MonoString;
static void *(*g_mono_string_new)(void *domain, const char *str) = nullptr;
static char *(*g_mono_string_to_utf8)(void *) = nullptr;
static void *(*g_MemoryStream_ctor)(void *, const char *, int) = nullptr;

static bool g_mono_helpers_ready = false;
void pph_toolbox_init_mono(void *domain,
                           void *(*str_new)(void *, const char *),
                           char *(*str_utf8)(void *))
{
    Root_Domain = static_cast<MonoObject *>(domain);
    g_mono_string_new = str_new;
    g_mono_string_to_utf8 = str_utf8;
    g_mono_helpers_ready = true;
    pph_install_icon();
}

static void *mstr(const char *s)
{
    if (!g_mono_string_new || !Root_Domain) return nullptr;
    return g_mono_string_new(Root_Domain, s);
}

/* ── Settings resource name (same as OnionHEN's debug_settings_xml) ─────── */
static const char kDebugSettingsResource[] =
    "Sce.Vsh.ShellUI.Legacy.src.Sce.Vsh.ShellUI.Settings.Plugins"
    ".DebugSettings.data.debug_settings.xml";

/* ── Build the PS Play Toolbox page XML ──────────────────────────────────── */
static std::string build_psplay_toolbox_xml(void)
{
    /* Read live state from ppd */
    static char s_status[24]{}, s_title[256]{}, s_pos[24]{}, s_dur[24]{}, s_vol[8]{};
    static char s_dl_name[200]{}, s_dl_pct[8]{};
    if (FILE *f = fopen("/data/ps_play/ppd/state", "rb"))
    {
        char ln[512];
        while (fgets(ln, sizeof ln, f))
        {
            ln[strcspn(ln, "\r\n")] = 0;
            if (!strncmp(ln,"status=",7)) strncpy(s_status,ln+7,23);
            else if (!strncmp(ln,"title=",6)) strncpy(s_title,ln+6,255);
            else if (!strncmp(ln,"pos=",4)) strncpy(s_pos,ln+4,23);
            else if (!strncmp(ln,"dur=",4)) strncpy(s_dur,ln+4,23);
            else if (!strncmp(ln,"vol=",4)) strncpy(s_vol,ln+4,7);
        }
        fclose(f);
    }
    const bool playing = strcmp(s_status,"playing")==0 || strcmp(s_status,"paused")==0;
    if (FILE *f = fopen("/data/ps_play/config/dl_progress.txt","rb"))
    { fscanf(f,"%199[^|]|%7s",s_dl_name,s_dl_pct); fclose(f); }

    const bool pph_alive = access("/data/ps_play/pph/pph_daemon.pid", F_OK) == 0;
    const bool ppd_alive = access("/data/ps_play/ppd/state", F_OK) == 0;

    ps5ui::Page page("id_psplay_toolbox", "PS Play");
    page.root_icon(std::string(kPPhIconDst));

    /* ── Musica ───────────────────────────────────────────────────────────── */
    page.group("id_grp_music", playing ? "Musica — in riproduzione" : "Musica",
               [&](ps5ui::Group &g)
    {
        if (playing)
        {
            char posStr[48];
            int ps = atoi(s_pos), pd = atoi(s_dur);
            if (pd > 0) snprintf(posStr,sizeof posStr,"%d:%02d / %d:%02d", ps/60,ps%60,pd/60,pd%60);
            else snprintf(posStr,sizeof posStr,"%d:%02d", ps/60,ps%60);
            g.label("id_music_title", s_title[0] ? s_title : "—");
            g.label("id_music_pos", posStr, ps5ui::Style::Center);
            g.button("id_music_pause", strcmp(s_status,"paused")==0 ? "Riprendi" : "Pausa",
                     std::nullopt, std::nullopt, std::nullopt, ps5ui::Style::None);
            g.button("id_music_prev", "◀◀  Precedente");
            g.button("id_music_next", "Successivo  ▶▶");
            g.button("id_music_stop", "■  Stop",
                     std::nullopt, "Ferma la riproduzione e chiude il servizio");
            char volStr[16]; snprintf(volStr,sizeof volStr,"Volume: %s%%", s_vol[0]?s_vol:"100");
            g.label("id_music_vol", volStr);
        }
        else
        {
            g.label("id_music_idle",
                    ppd_alive ? "Il servizio è avviato ma non sta riproducendo"
                               : "Nessuna musica — avvia la riproduzione da PS Play");
            g.button("id_open_psplay", "Apri PS Play",
                     std::nullopt, "Vai all'app per scegliere la musica");
        }
    });

    /* ── Download ─────────────────────────────────────────────────────────── */
    page.group("id_grp_dl", "Download", [&](ps5ui::Group &g)
    {
        if (s_dl_name[0])
        {
            char pct[64]; snprintf(pct,sizeof pct,"%s%%", s_dl_pct);
            g.label("id_dl_name", s_dl_name);
            g.label("id_dl_pct", pct, ps5ui::Style::Center);
        }
        else
            g.label("id_dl_none", "Nessun download in corso");
        g.button("id_open_dl", "Vai ai download in PS Play");
    });

    /* ── PS Play HEN ──────────────────────────────────────────────────────── */
    page.group("id_grp_pph", "PS Play HEN", [&](ps5ui::Group &g)
    {
        g.label("id_pph_status",
                pph_alive ? "Attivo — SceShellUI iniettato"
                           : "Non attivo (rilanciare kstuff + PS Play)");
        g.button("id_pph_reload", "Ricarica PPH",
                 std::nullopt, "Invia pph_daemon.elf a elfldr :9021");
        g.label("id_pph_ver", "GPL-3.0-or-later — basato su OnionHEN di LightningMods");
    });

    /* ── Overlay ──────────────────────────────────────────────────────────── */
    page.group("id_grp_overlay", "Overlay", [&](ps5ui::Group &g)
    {
        g.toggle("id_overlay_minibar", "Mini-bar musicale in Home", ppd_alive,
                 std::nullopt, "♫ titolo + posizione in cima alla Home");
        g.label("id_overlay_hint",
                "Touchpad: apri pannello completo | L3+R3 (1 s): apri/chiudi");
    });

    return page.build();
}

/* ── GetManifestResourceStream hook ─────────────────────────────────────── */
// Forward: homeui patch from homeui_top_nav_patch.cpp (covers fw 2.30 - 12.20)
void patch_homeui_top_nav(unsigned char *buffer, int *size_ptr, int buffer_capacity);

using ManifestFn = uint64_t(*)(uint64_t, void *);
ManifestFn g_manifest_orig = nullptr;

/* Called from pph_hooks.cpp after Phase 2 */
static uint64_t (*g_MemoryStream_new_from_bytes)(void *, const char *, int) = nullptr;

extern "C" uint64_t pph_manifest_hook(uint64_t inst, MonoString *filename)
{
    if (!g_mono_string_to_utf8 || !filename)
        return g_manifest_orig ? g_manifest_orig(inst, filename) : 0;

    const char *name_raw = g_mono_string_to_utf8(filename);
    const bool is_ours = name_raw &&
        (strstr(name_raw, "debug_settings.xml") || strstr(name_raw, "DebugSettings"));

    if (!is_ours || !g_mono_string_new || !g_MemoryStream_new_from_bytes)
        return g_manifest_orig ? g_manifest_orig(inst, filename) : 0;

    static std::string xml; /* keep alive — SceShellUI may reference the string */
    xml = build_psplay_toolbox_xml();
    TLOG("toolbox XML: %zu bytes", xml.size());
    /* Return a managed MemoryStream wrapping our XML bytes */
    return g_MemoryStream_new_from_bytes(Root_Domain, xml.c_str(), (int)xml.size());
}

/* ── CxmlUri hook: Settings icon → PS Play icon ─────────────────────────── */
using CxmlUriFn = void *(*)(void *, void *);
CxmlUriFn g_cxmluri_orig = nullptr;

extern "C" void *pph_cxmluri_hook(void *inst, void *uri)
{
    if (!uri || !g_mono_string_to_utf8 || !g_mono_string_new)
        return g_cxmluri_orig ? g_cxmluri_orig(inst, uri) : uri;

    const char *s = g_mono_string_to_utf8(uri);
    if (s && strstr(s, "icon_setting"))
    {
        TLOG("CxmlUri: redirecting icon_setting -> psplay.png");
        return g_mono_string_new(Root_Domain, kPPhIconDst);
    }
    return g_cxmluri_orig ? g_cxmluri_orig(inst, uri) : uri;
}

/* ── Home top-nav React bundle patch (fw 4.00) ───────────────────────────── */
/* OnionHEN replaces the "download_error" icon button that SceShellUI shows in
 * the top-nav row with a custom one linking to its toolbox URI.
 * We do the same, swapping it for our URI "PSPlay?NavUI=1".
 * The signature below matches fw 4.00 (RNPS bundle, Hermes bytecode).
 *
 * NOTE: this is a binary patch applied in-process on the already-loaded JS
 * bundle in memory — same technique as OnionHEN's homeui_top_nav_patch.cpp.
 * We search for the old export alias and the old button source prefix,
 * then overwrite them with our versions (same byte length). */

/* fw 4.x export alias in the SystemIcon module */
static const unsigned char kOld4xExportAlias[] = {'t','.','F','p','s','=','h'};
static const unsigned char kNew4xExportAlias[] = {'t','.','A','p','p','=','b'};
/* fw 4.x old AppError source prefix (first 80 bytes, enough for unique match) */
static const char kOld4xAppErrorPrefix[] =
    "var b=(0,u().memo)((function(){var e=(0,f.default)().sendClientApplicationErrorEvent;";
/* fw 4.x new button source prefix — same length, uses our URI + icon */
static const char kNew4xAppErrorPrefix[] =
    "var b=(0,u().memo)((function(){var e=(0,c.useInteractivePress)({link:\"PSPlay?NavUI=1\"});";

static void patch_bytes(unsigned char *buf, size_t sz,
                        const void *old_p, const void *new_p, size_t len)
{
    for (size_t i = 0; i + len <= sz; ++i)
        if (memcmp(buf + i, old_p, len) == 0)
        {
            memcpy(buf + i, new_p, len);
            TLOG("top-nav patch applied at offset %zu", i);
            return;
        }
    TLOG("top-nav patch: pattern not found (fw mismatch?)");
}

/* Called once from pph_mono.cpp after the Hermes bytecode is known to be mapped */
extern "C" void pph_patch_home_topnav(unsigned char *bundle, size_t bundle_sz)
{
    if (!bundle || !bundle_sz) return;
    /* 1. Export alias (7 bytes, exact length match — safe in-place) */
    patch_bytes(bundle, bundle_sz,
                kOld4xExportAlias, kNew4xExportAlias, sizeof kOld4xExportAlias);
    /* 2. Button source prefix: only if same length (we pad with a space if needed) */
    const size_t old_len = sizeof kOld4xAppErrorPrefix - 1;
    const size_t new_len = sizeof kNew4xAppErrorPrefix - 1;
    if (new_len <= old_len)
    {
        static char padded[sizeof kOld4xAppErrorPrefix];
        memcpy(padded, kNew4xAppErrorPrefix, new_len);
        memset(padded + new_len, ' ', old_len - new_len);
        patch_bytes(bundle, bundle_sz, kOld4xAppErrorPrefix, padded, old_len);
    }
    else TLOG("new button prefix longer than old (%zu > %zu) — skipping source patch", new_len, old_len);
}

/* ── uri_boot_hook: PSPlay?NavUI=1 → open the debug-settings toolbox ─────── */
static const char kPPhNavUri[] = "PSPlay?NavUI=1";
static const char kDebugSettingsUri[] =
    "settings://system?contentId=NPXS40008&settings=DebugSettings";

using UriBoot2Fn = bool(*)(void *, int);
UriBoot2Fn g_uriboot_orig = nullptr;

/* v1.005: open the real system toolbox (the debug-settings page we populate) from code - e.g. the L3+R3 hold. This is
 * the SAME route etaHEN/OnionHEN use, so the full toolbox opens, not just our mini panel. */
extern "C" bool pph_open_system_toolbox(void)
{
    if (!g_uriboot_orig || !g_mono_string_new || !Root_Domain) return false;
    void *uri = g_mono_string_new(Root_Domain, kDebugSettingsUri);
    if (!uri) return false;
    TLOG("opening system toolbox (L3+R3)");
    return g_uriboot_orig(uri, 0);
}

extern "C" bool pph_uriboot_hook(void *uri_mono, int opt)
{
    if (g_mono_string_to_utf8 && uri_mono)
    {
        const char *u = g_mono_string_to_utf8(uri_mono);
        if (u && strcmp(u, kPPhNavUri) == 0)
        {
            TLOG("PSPlay?NavUI=1 - opening toolbox");
            void *new_uri = g_mono_string_new ? g_mono_string_new(Root_Domain, kDebugSettingsUri) : nullptr;
            return g_uriboot_orig ? g_uriboot_orig(new_uri ? new_uri : uri_mono, opt) : false;
        }
    }
    return g_uriboot_orig ? g_uriboot_orig(uri_mono, opt) : false;
}

/* PPH asset hook — called from pph_mono.cpp Phase 2 via a hook on the Mono
 * asset loader that feeds the Home RNPS/Hermes bundle to patch_homeui_top_nav.
 * Covers firmware 2.30 through 12.20 using OnionHEN's validated profile table. */
extern "C" void pph_asset_hook(unsigned char *buf, int *sz, int cap)
{
    if (buf && sz && *sz > 4)
        patch_homeui_top_nav(buf, sz, cap);
}

/* PPH v10.01: the hook that makes the Home shortcut happen at all. SceShellUI decrypts each RNPS bundle with
 * ioctl(0xC0105203); right after it, the Home bundle is plain in memory and patch_homeui_top_nav (OnionHEN's profile
 * table, fw 2.30-12.20) edits it. Like OnionHEN's ioctl_hook, the whole function is replaced: the system call is made
 * here (no trampoline needed). Before v10.01 nothing called the patch: the shortcut could not appear on any firmware. */
extern "C" off_t __syscall(quad_t, ...);
struct PphRnpsArgs { void *buffer; int size; int error; };
static int g_rnps_seen = 0;
extern "C" int pph_ioctl_hook(int fd, unsigned long request, void *argp)
{
    const int ret = (int)__syscall(0x36, fd, request, argp); /* SYS_ioctl */
    if (ret == 0 && request == 0xC0105203UL && argp)
    {
        PphRnpsArgs *a = static_cast<PphRnpsArgs *>(argp);
        if (a->buffer && a->size > 0)
        {
            if (g_rnps_seen < 40)
            {
                const unsigned char *b = static_cast<const unsigned char *>(a->buffer);
                TLOG("RNPS bundle decrypted: %d bytes, head %02x %02x %02x %02x", a->size, b[0], b[1], b[2], b[3]);
            }
            ++g_rnps_seen;
            patch_homeui_top_nav(static_cast<unsigned char *>(a->buffer), &a->size, a->size);
        }
    }
    return ret;
}
