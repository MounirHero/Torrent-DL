// ps5-homebrew-ui - Torrent & DL (PTDL00000): stub del motore WebKit (Matrix).
// Copyright (C) 2026 BlackBearReloaded / InsideMatrixDev
// SPDX-License-Identifier: GPL-3.0-or-later
//
// PTDL non ha il browser. Il ramo "Matrix" in src/main.cpp e' gia' MORTO a
// runtime per PTDL (is_ptdl() lo salta: nessun marker, nessun titolo MTRX).
// Questi stub soddisfano solo il linker: cosi' wk_engine_* (src/ppcore, WebKit)
// non e' referenziato, e --gc-sections tiene fuori ppcore/FFmpeg/WebKit dall'eboot.
// Tutto il resto che main.cpp usa (psplay::display_hz, hen_already_root,
// PSPLAY_VERSION_FULL) e' header-only o viene da util psplay compilate dal build snello.

extern "C"
{
int wk_engine_start_standalone(int, int, float, const char *,
                               void (*)(const unsigned char *, int, int, float)) { return -1; }
void wk_engine_input(int, int, int, int, int) {}
void wk_engine_open(const char *) {}
void wk_engine_stop(void) {}
int wk_engine_state(void) { return 3; } // 3 = ended: un eventuale loop matrix esce subito
int wk_engine_frames(void) { return 0; }
void wk_engine_css_size(int *w, int *h) { if (w) *w = 1920; if (h) *h = 1080; }
const char *wk_probe2_status(void) { return "disabled (PTDL)"; }
}

// La musica di sfondo (src/audio/music.cpp) sa anche riprodurre stream HTTPS; le
// due fwd sono implementate in tls.hpp (mbedtls) nella build piena di PS Play.
// PTDL non trasmette musica dalla rete: lo stub fallisce, cosi' il player usa
// solo i brani .ogg inclusi e il linker non tira dentro mbedTLS.
//
// NB: net.hpp le dichiara 'inline', quindi NON includiamo net.hpp (altrimenti la
// definizione erediterebbe il linkage inline e non emetterebbe il simbolo).
// Bastano una forward-declaration di Url e la firma esatta per dare linkage
// esterno (il nome manglato coincide con il riferimento di music.cpp).
#include <string>
namespace psplay
{
struct Url;
int https_get_url_fwd(const Url &, std::string &, int) { return -1; }
int https_request_fwd(const Url &, const char *, const std::string &,
                      const std::string &, std::string &, int) { return -1; }
} // namespace psplay
