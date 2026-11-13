// v8.97: the web panel's own view of the shop catalogs.
// Same folders, same section names (section_for) and the same tolerant parser (psplay::catalog::parse) as the app's
// load_shop_catalogs, so the panel shows every catalog the console has - also the ones never opened on the console and
// the ones not named ps5..ps1 (the old panel had five fixed slots). Parsed files are cached by size + mtime.
#include "psplay/catalog_parse.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <set>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace
{
struct Sec
{
    std::string name, file, dir, path, err;
    long long size = -1;
    long mtime = -1;
    int seen = 0;
    std::vector<psplay::catalog::Item> items;
};
std::mutex g_mx;
std::vector<Sec> g_secs;

std::string section_for(const std::string &fname) // as the app (load_shop_catalogs)
{
    const std::string low = psplay::catalog::lower(fname);
    static const struct { const char *file, *label; } k[] = {{"ps5.json", "PS5"}, {"ps4.json", "PS4"}, {"ps3.json", "PS3"},
                                                             {"ps2.json", "PS2"}, {"ps1.json", "PS1"}, {"evox.json", "EVOX"}};
    for (const auto &e : k)
        if (low == e.file) return e.label;
    std::string base = fname;
    const std::size_t dot = base.rfind('.');
    if (dot != std::string::npos) base = base.substr(0, dot);
    for (char &c : base)
        if (c == '_' || c == '-') c = ' ';
    if (base.size() > 24) base = base.substr(0, 24);
    return base.empty() ? std::string("Catalog") : base;
}
void jesc(std::string &o, const std::string &s)
{
    static const char hx[] = "0123456789abcdef";
    for (unsigned char c : s)
    {
        if (c == '"' || c == '\\') { o += '\\'; o += static_cast<char>(c); }
        else if (c == '\n') o += "\\n";
        else if (c < 32) { o += "\\u00"; o += hx[c >> 4]; o += hx[c & 15]; }
        else o += static_cast<char>(c);
    }
}
char *dup(const std::string &s)
{
    char *p = static_cast<char *>(std::malloc(s.size() + 1));
    if (p) std::memcpy(p, s.c_str(), s.size() + 1);
    return p;
}
bool read_file(const std::string &path, std::string &out)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char b[16384];
    std::size_t n;
    out.clear();
    while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.append(b, n);
    std::fclose(f);
    return true;
}
// the folders of the app, in its order; a file name seen in an earlier folder wins
void rescan(const char *root)
{
    const std::string dirs[] = {std::string(root) + "/catalogs", "/mnt/usb0/ps_play/catalogs", "/mnt/usb1/ps_play/catalogs",
                                "/mnt/usb0/catalogs", "/mnt/usb1/catalogs"};
    std::vector<Sec> next;
    std::set<std::string> seen_names;
    for (const std::string &dir : dirs)
    {
        DIR *d = ::opendir(dir.c_str());
        if (!d) continue;
        std::vector<std::string> files;
        while (dirent *de = ::readdir(d))
        {
            const std::string low = psplay::catalog::lower(de->d_name);
            if (low.size() < 6 || low.rfind(".json") != low.size() - 5) continue;
            if (low == "ps5_art.json") continue; // an image table, not a catalog
            files.push_back(de->d_name);
        }
        ::closedir(d);
        std::sort(files.begin(), files.end());
        for (const std::string &fn : files)
        {
            const std::string key = psplay::catalog::lower(fn);
            if (!seen_names.insert(key).second) continue;
            Sec s;
            s.file = fn;
            s.dir = dir;
            s.path = dir + "/" + fn;
            s.name = section_for(fn);
            struct stat st {};
            if (::stat(s.path.c_str(), &st) != 0) continue;
            const long long size = static_cast<long long>(st.st_size);
            const long mtime = static_cast<long>(st.st_mtime);
            auto old = std::find_if(g_secs.begin(), g_secs.end(), [&](const Sec &o) { return o.path == s.path; });
            if (old != g_secs.end() && old->size == size && old->mtime == mtime) { next.push_back(std::move(*old)); continue; }
            s.size = size;
            s.mtime = mtime;
            std::string body;
            if (size > (512LL << 20)) s.err = "file too big (over 512 MB)"; // v9.98: was 64 MB
            else if (!read_file(s.path, body)) s.err = "cannot read the file";
            else
            {
                s.items = psplay::catalog::parse(body, &s.seen);
                if (s.items.empty()) s.err = s.seen ? "no entry has both a title and a link" : "not a catalog (no list of entries found)";
            }
            next.push_back(std::move(s));
        }
    }
    g_secs.swap(next);
}
} // namespace

extern "C" char *pp_shop2_list_json(const char *root)
{
    std::lock_guard<std::mutex> lk(g_mx);
    rescan(root);
    std::string o = "{\"sections\":[";
    for (std::size_t i = 0; i < g_secs.size(); ++i)
    {
        const Sec &s = g_secs[i];
        o += i ? "," : "";
        o += "{\"i\":" + std::to_string(i) + ",\"name\":\"";
        jesc(o, s.name);
        o += "\",\"file\":\"";
        jesc(o, s.file);
        o += "\",\"dir\":\"";
        jesc(o, s.dir);
        o += "\",\"usb\":" + std::string(s.dir.rfind("/mnt/usb", 0) == 0 ? "true" : "false");
        o += ",\"count\":" + std::to_string(s.items.size()) + ",\"bytes\":" + std::to_string(s.size) + ",\"err\":\"";
        jesc(o, s.err);
        o += "\"}";
    }
    o += "],\"dir\":\"";
    jesc(o, std::string(root) + "/catalogs");
    o += "\"}";
    return dup(o);
}

// one section's items: search q (case-insensitive, title and description), page from/n
extern "C" char *pp_shop2_items_json(const char *root, int sec, int from, int n, const char *q)
{
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_secs.empty()) rescan(root);
    if (sec < 0 || sec >= static_cast<int>(g_secs.size())) return dup("{\"total\":0,\"items\":[]}");
    if (n <= 0 || n > 96) n = 48;
    if (from < 0) from = 0;
    const std::string ql = psplay::catalog::lower(q ? q : "");
    const Sec &s = g_secs[static_cast<std::size_t>(sec)];
    std::vector<const psplay::catalog::Item *> hit;
    for (const auto &it : s.items)
        if (ql.empty() || psplay::catalog::lower(it.name).find(ql) != std::string::npos || psplay::catalog::lower(it.desc).find(ql) != std::string::npos)
            hit.push_back(&it);
    std::string o = "{\"total\":" + std::to_string(hit.size()) + ",\"name\":\"";
    jesc(o, s.name);
    o += "\",\"items\":[";
    for (int k = from; k < static_cast<int>(hit.size()) && k < from + n; ++k)
    {
        const auto &it = *hit[static_cast<std::size_t>(k)];
        o += k > from ? "," : "";
        o += "{\"t\":\"";
        jesc(o, it.name);
        o += "\",\"p\":\"";
        jesc(o, it.poster);
        o += "\",\"d\":\"";
        std::string d = it.desc;
        if (d.size() > 600) // cut on a character boundary (UTF-8)
        {
            std::size_t cut = 600;
            while (cut > 0 && (static_cast<unsigned char>(d[cut]) & 0xC0) == 0x80) --cut;
            d = d.substr(0, cut) + "...";
        }
        jesc(o, d);
        o += "\",\"lk\":[";
        for (std::size_t m = 0; m < it.links.size() && m < 40; ++m)
        {
            o += m ? "," : "";
            o += "{\"n\":\"";
            jesc(o, it.links[m].first);
            o += "\",\"u\":\"";
            jesc(o, it.links[m].second);
            o += "\"}";
        }
        o += "]}";
    }
    o += "]}";
    return dup(o);
}

// how many usable entries a catalog body has (0 = not a catalog); used before saving one added from the panel
extern "C" int pp_shop2_validate(const char *body, size_t len, int *seen)
{
    int sn = 0;
    const auto items = psplay::catalog::parse(std::string(body ? body : "", body ? len : 0), &sn);
    if (seen) *seen = sn;
    return static_cast<int>(items.size());
}
