// PS Play v10.02 - translations for the service modules (src/psplay/*.hpp). They are written in English;
// L("English") returns the text in the UI language: Italian from the table below, the other languages through the
// app's own table (hook set by the UI), English otherwise. The UI keeps lang() up to date.
#pragma once

#include <cstring>
#include <string>
#include <unordered_map>

namespace psplay
{
namespace i18n
{
inline int &lang() { static int l = 0; return l; } // 0 English, 1 Italian, >= 2 other languages
using Lookup = const char *(*)(int, const char *);
inline Lookup &hook() { static Lookup h = nullptr; return h; }
inline const std::unordered_map<std::string, const char *> &it_table(); // i18n_it.hpp
} // namespace i18n

inline const char *L(const char *en)
{
    const int l = i18n::lang();
    if (l == 1)
    {
        const auto &t = i18n::it_table();
        const auto f = t.find(en);
        return f == t.end() ? en : f->second;
    }
    if (l >= 2 && i18n::hook())
        if (const char *t = i18n::hook()(l, en)) return t;
    return en;
}
} // namespace psplay

#include "psplay/i18n_it.hpp"
