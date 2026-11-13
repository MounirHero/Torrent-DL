// PS Play v10.02 - the user's content region: a 2-letter country code (ISO 3166-1, uppercase) and a language code
// (ISO 639-1, lowercase). Used by the online services (Dailymotion, Radio Browser, Invidious, Podcast Index, YouTube...)
// instead of a fixed country. Saved in /data/ps_play/config/region.cfg; defaults to the console's region, else US/en.
#pragma once

#include "psplay/paths.hpp"

#include <cctype>
#include <cstdio>
#include <string>
#include <sys/stat.h>

namespace psplay
{
namespace region
{
inline std::string &country()
{
    static std::string c;
    if (c.empty())
    {
        if (FILE *f = std::fopen(dp("/data/ps_play/config/region.cfg"), "rb"))
        {
            char b[8] = {0};
            if (std::fgets(b, sizeof b, f)) { for (int i = 0; i < 2 && b[i]; ++i) c += static_cast<char>(std::toupper(static_cast<unsigned char>(b[i]))); }
            std::fclose(f);
        }
        if (c.size() != 2) c = "US";
    }
    return c;
}
inline std::string lang_of(const std::string &cc) // a good default UI/content language for a country
{
    static const struct { const char *c, *l; } k[] = {
        {"IT", "it"}, {"ES", "es"}, {"MX", "es"}, {"AR", "es"}, {"FR", "fr"}, {"DE", "de"}, {"AT", "de"}, {"PT", "pt"},
        {"BR", "pt"}, {"NL", "nl"}, {"PL", "pl"}, {"RU", "ru"}, {"JP", "ja"}, {"KR", "ko"}, {"CN", "zh"}, {"TW", "zh"},
        {"TR", "tr"}, {"SE", "sv"}, {"NO", "no"}, {"DK", "da"}, {"FI", "fi"}, {"GR", "el"}, {"CZ", "cs"}, {"HU", "hu"},
        {"RO", "ro"}, {"UA", "uk"}, {"IN", "hi"}, {"ID", "id"}, {"TH", "th"}, {"VN", "vi"}};
    for (const auto &e : k) if (cc == e.c) return e.l;
    return "en";
}
inline std::string lang() { return lang_of(country()); }
inline void set(const std::string &cc)
{
    std::string c;
    for (int i = 0; i < 2 && i < static_cast<int>(cc.size()); ++i) c += static_cast<char>(std::toupper(static_cast<unsigned char>(cc[i])));
    if (c.size() != 2) return;
    country() = c;
    ::mkdir(dp("/data/ps_play/config"), 0777);
    if (FILE *f = std::fopen(dp("/data/ps_play/config/region.cfg"), "wb")) { std::fprintf(f, "%s\n", c.c_str()); std::fclose(f); }
}
// a short list for the settings picker (country code + English name)
struct Entry { const char *code, *name; };
inline const Entry *list(int &n)
{
    static const Entry e[] = {
        {"US", "United States"}, {"GB", "United Kingdom"}, {"IT", "Italy"}, {"ES", "Spain"}, {"FR", "France"},
        {"DE", "Germany"}, {"PT", "Portugal"}, {"BR", "Brazil"}, {"MX", "Mexico"}, {"AR", "Argentina"},
        {"NL", "Netherlands"}, {"PL", "Poland"}, {"RU", "Russia"}, {"JP", "Japan"}, {"KR", "South Korea"},
        {"CN", "China"}, {"TR", "Turkey"}, {"SE", "Sweden"}, {"NO", "Norway"}, {"DK", "Denmark"}, {"FI", "Finland"},
        {"GR", "Greece"}, {"CZ", "Czechia"}, {"RO", "Romania"}, {"UA", "Ukraine"}, {"IN", "India"}, {"ID", "Indonesia"},
        {"TH", "Thailand"}, {"VN", "Vietnam"}, {"AU", "Australia"}, {"CA", "Canada"}};
    n = static_cast<int>(sizeof e / sizeof e[0]);
    return e;
}
} // namespace region
} // namespace psplay
