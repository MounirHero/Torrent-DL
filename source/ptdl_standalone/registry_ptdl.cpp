// ps5-homebrew-ui - Torrent & DL (PTDL00000): registro autonomo (solo torrentdl).
// Copyright (C) 2026 BlackBearReloaded / InsideMatrixDev
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Variante autonoma di registry.cpp. L'eboot e' SOLO Torrent & DL: nessun
// PS Play, nessun PYMS, nessun controllo del titolo. tools/build-ptdl.sh
// compila questo file AL POSTO di registry.cpp, cosi' il linker tira dentro
// solo make_torrentdl (e non make_psplay / make_pyms = tutta PS Play).

#include "concepts/concepts.hpp"

namespace hui::concepts
{
std::unique_ptr<app::Concept> make_torrentdl(app::Context &context); // src/concepts/torrentdl.cpp
}

namespace hui::app
{
bool is_ptdl() { return true; }
bool is_pyms() { return false; }

std::span<const ConceptFactory> concept_registry()
{
    static constexpr ConceptFactory kTorrentDl[] = {
        concepts::make_torrentdl,
    };
    return std::span<const ConceptFactory>(kTorrentDl);
}
} // namespace hui::app
