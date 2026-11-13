// PS Play 3.0 - Individuazione root dati (sandbox-aware).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "psplay/plog.hpp"

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace psplay
{

// v7.7: breadcrumb anti-crash. Ultimo marcatore significativo; il crash handler
// lo scrive in crash.log cosi' sappiamo ESATTAMENTE dove e' morto il processo.
inline char g_crumb[192] = "boot";
inline void crumb(const char *s)
{
    if (!s)
        return;
    std::size_t i = 0;
    for (; i + 1 < sizeof(g_crumb) && s[i]; ++i)
        g_crumb[i] = s[i];
    g_crumb[i] = 0;
    psplay::log::crumb(s); // v7.8: storico degli ultimi 64 nel crash log
}
inline void crumb(const std::string &s) { crumb(s.c_str()); }

// La sandbox di un titolo PS5 non vede /data ne' /mnt/usb0: in quel caso la
// cartella dati vive nello storage del titolo (/download0/ps_play), raggiunta
// via FTP come /mnt/sandbox/PPSA01475_000/download0/ps_play. Se un HEN senza
// sandbox espone /data, viene preferita per compatibilita' con l'ELF.
inline std::string &data_root_store()
{
    static std::string root;
    return root;
}

inline const std::string &data_root()
{
    return data_root_store();
}

// true quando il jailbreak all'avvio e' riuscito (root + fs completo)
inline bool g_root = false;
inline int g_app_uid = -1; // v9.77: the app user before PS Play made itself root (prospero-win titles run as it)

// v6.4: trim del preset equalizzatore sul bus musica (1.0 = flat)
inline float g_eq_gain = 1.0f;

inline void init_data_root()
{
    std::string &r = data_root_store();
    if (!r.empty())
        return;
    ::mkdir("/data/ps_play", 0755);
    FILE *t = std::fopen("/data/ps_play/.wtest", "wb");
    if (t)
    {
        std::fclose(t);
        ::remove("/data/ps_play/.wtest");
        r = "/data/ps_play";
    }
    else
    {
        r = "/download0/ps_play";
    }
    ::mkdir(r.c_str(), 0755);
    for (const char *sub : {"downloads", "roms", "payloads", "cheats", "saves", "iptv", "logs"})
        ::mkdir((r + "/" + sub).c_str(), 0755);
    for (const char *sub : {"roms/ps1", "roms/ps2", "roms/ps3", "roms/retro"})
        ::mkdir((r + "/" + sub).c_str(), 0755);
}

// v7.8: REGRESSIONE v7.7 corretta. Se il jailbreak riesce in background dopo
// l'avvio, la root restava /download0/ps_play per tutta la sessione: shop,
// IPTV, ROM, payload e cataloghi non vedevano i file veri in /data/ps_play.
// Da chiamare SOLO dal main thread. Ritorna true se la root e' cambiata.
inline bool refresh_data_root()
{
    std::string &r = data_root_store();
    if (r == "/data/ps_play")
        return false;
    ::mkdir("/data/ps_play", 0755);
    FILE *t = std::fopen("/data/ps_play/.wtest", "wb");
    if (!t)
        return false;
    std::fclose(t);
    ::remove("/data/ps_play/.wtest");
    const std::string old = r;
    r.clear();
    init_data_root(); // ora sceglie /data/ps_play e crea le sottocartelle
    if (r != "/data/ps_play")
    {
        r = old;
        return false;
    }
    return true;
}

// Riscrive i percorsi legacy /data/ps_play/... sulla root effettiva.
// Puntatore valido fino alla chiamata successiva sullo stesso thread.
inline const char *dp(const std::string &path)
{
    // v9.99: thread_local - it was ONE buffer for every thread: two threads calling dp() at once (the main thread drawing
    // and a download / web panel / extraction worker) rewrote and freed the same string -> abort in free() (log #51:
    // draw_settings -> psplay::dp -> __wrap_free -> abort; the same libc abort address is in most of the SIGABRT crashes
    // of the history: settings, music, video, browser pages). Valid until the next call on the same thread.
    // v10.00: plain char buffers (a thread_local std::string needs __cxa_thread_atexit_impl, which the PS5 SDK does not
    // export), four per thread in turn - two dp() results in one call (rename(dp(a), dp(b))) no longer overwrite each other
    thread_local char ring[4][1024];
    thread_local unsigned next = 0;
    char *out = ring[next++ & 3u];
    static const char kLegacy[] = "/data/ps_play";
    if (path.rfind(kLegacy, 0) == 0)
        std::snprintf(out, sizeof ring[0], "%s%s", data_root().c_str(), path.c_str() + (sizeof kLegacy - 1));
    else
        std::snprintf(out, sizeof ring[0], "%s", path.c_str());
    return out;
}

} // namespace psplay
