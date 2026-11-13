// PS Play - compatibilita': psplay::plog(tag, msg) -> sistema di log v7.8 (plog.hpp).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "psplay/plog.hpp"

#include <cstring>
#include <string>

namespace psplay
{

// Le vecchie chiamate non avevano livello: un messaggio che parla di errore
// viene promosso a warning cosi' finisce anche in errors.log.
inline log::Level plog_guess_level(const std::string &msg)
{
    static const char *const kBad[] = {"fallit", "errore", "error", "fail", "crash",
                                       "impossibile", "timeout", "rifiut", "non trovat"};
    std::string low = msg;
    for (char &c : low)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + 32);
    for (const char *k : kBad)
        if (low.find(k) != std::string::npos)
            return log::Level::warn;
    return log::Level::info;
}

inline void plog(const char *comp, const std::string &msg)
{
    log::write(plog_guess_level(msg), comp, "", "", 0, msg);
}

} // namespace psplay
