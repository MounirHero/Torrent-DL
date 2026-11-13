// PS Play Native GL v7.9 - accesso C++ ai moduli C dell'ELF importati in src/ppcore.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "ppcore/psport_common.h"

extern "C"
{
#include "ppcore/pp_iptv.h"
#include "ppcore/pp_epg.h"
#include "ppcore/pp_xtream.h"
#include "ppcore/pp_subtrans.h"
#include "ppcore/pp_clock.h"
    int pp_http_download_file(const char *url, const char *dest, char *err, size_t cap);
}

namespace ppcore
{
// backend HTTP per i client psport (Xtream, ...) costruito su psplay::http_*
psport_http *http();
// "http://host:8080/qualcosa" -> scheme, host, port (0 = predefinita)
// v7.11: lingua di destinazione del traduttore (indice di pp_subtrans, 0 = spento)
void set_sub_trans_index(int index);
bool parse_base_url(const std::string &base, std::string &scheme, std::string &host, int &port);
} // namespace ppcore
