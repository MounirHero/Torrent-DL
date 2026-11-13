// ps5-homebrew-ui - Registro UI: solo PS Play (build standalone PPSA01475).
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "concepts/concepts.hpp"
#include <cstdio>
#include <cstring>

namespace hui::concepts
{
std::unique_ptr<app::Concept> make_pyms(app::Context &context); // PYMS (PYMS00000): src/concepts/pyms.cpp
std::unique_ptr<app::Concept> make_torrentdl(app::Context &context); // Torrent & DL (PTDL00000), src/concepts/torrentdl.cpp
}
namespace hui::app
{

// Torrent & DL (PTDL00000) is the same eboot with its own param.json: the title decides the app
// Torrent & DL (PTDL00000) and PYMS (PYMS00000) are the same eboot with their own param.json: the title decides the app
static int app_kind() // 0 PS Play, 1 Torrent & DL, 2 PYMS
{
    static int v = -1;
    if (v < 0)
    {
        v = 0;
        if (FILE *f = std::fopen("/app0/sce_sys/param.json", "rb"))
        {
            char buf[8192] = {};
            const std::size_t n = std::fread(buf, 1, sizeof buf - 1, f);
            std::fclose(f);
            buf[n] = 0;
            v = std::strstr(buf, "\"PTDL0") ? 1 : std::strstr(buf, "\"PYMS0") ? 2 : 0;
        }
    }
    return v;
}
bool is_ptdl() { return app_kind() == 1; }
bool is_pyms() { return app_kind() == 2; }
std::span<const ConceptFactory> concept_registry()
{
    static constexpr ConceptFactory kPsPlay[] = {
        concepts::make_psplay,
    };
    static constexpr ConceptFactory kTorrentDl[] = {
        concepts::make_torrentdl,
    };
    static constexpr ConceptFactory kPyms[] = {
        concepts::make_pyms,
    };
    return is_ptdl() ? std::span<const ConceptFactory>(kTorrentDl) : is_pyms() ? std::span<const ConceptFactory>(kPyms) : std::span<const ConceptFactory>(kPsPlay);
}
} // namespace hui::app
