// cover_art.hpp — PS Play v1.005 PKG Matrix: icon0.png + pic0.png for a PS Classics app, never anonymous.
// Chain (first that works), cached per serial in <data>/cache/covers/<SERIAL>_icon0.png / _pic0.png / .src:
//   PS1 / PS2  1. cover by serial from xlenore's repositories (the ones PCSX2 and DuckStation use)
//                 https://raw.githubusercontent.com/xlenore/ps2-covers/main/covers/default/<SERIAL>.jpg
//                 https://raw.githubusercontent.com/xlenore/psx-covers/main/covers/default/<SERIAL>.jpg
//              2. the same repositories' 3D covers (.../covers/3d/<SERIAL>.png)
//   PSP        1. the disc's own PSP_GAME/ICON0.PNG (+ PIC1.PNG as the background)
//   all        last: a generated icon (platform colours, badge, title and serial in the app's fonts)
// Serial: the disc ID with a dash, no dot: SLUS_207.18 -> SLUS-20718, ULUS10041 -> ULUS-10041.
#pragma once

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "gfx/font.hpp"
#include "ppcore/pp_classics.h"
#include "psplay/cover_compose.hpp"
#include "psplay/image.hpp"
#include "psplay/net.hpp"

namespace psplay::cover {

inline std::string serial_of(const std::string &gid)
{
    std::string s;
    for (char c : gid) if (std::isalnum(static_cast<unsigned char>(c))) s += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (s.size() >= 5 && std::isalpha(static_cast<unsigned char>(s[3]))) s.insert(4, "-");
    return s;
}
inline bool file_exists(const std::string &p) { struct stat st {}; return ::stat(p.c_str(), &st) == 0 && st.st_size > 0; }
inline bool write_all(const std::string &path, const std::string &data)
{
    const std::string tmp = path + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    std::fclose(f);
    return ok && std::rename(tmp.c_str(), path.c_str()) == 0;
}
inline bool load_img(const std::string &path, Img &out)
{
    out = Img{};
    return image_decode(path, out.px, out.w, out.h, 2048) && out.w > 8 && out.h > 8 && out.px.size() == static_cast<std::size_t>(out.w) * out.h * 4;
}
inline const ::hui::gfx::Font *app_font(const char *name)
{   // loaded once per font, from the same place the UI loads them
    static std::vector<std::pair<std::string, ::hui::gfx::Font *>> cache;
    for (auto &c : cache) if (c.first == name) return c.second;
    std::string data;
    if (FILE *f = std::fopen((std::string("/app0/assets/fonts/") + name).c_str(), "rb")) { char b[65536]; std::size_t n; while ((n = std::fread(b, 1, sizeof b, f)) > 0) data.append(b, n); std::fclose(f); }
    auto *font = new ::hui::gfx::Font();
    if (data.empty() || !font->load(data)) { delete font; font = nullptr; }
    cache.push_back({name, font});
    return font;
}

struct Art { std::string icon, pic, source; };

// may block on the network (a few seconds at most per URL): call it from a worker thread
// retry_generated: a cached GENERATED icon is rebuilt (the console may have been offline the first time)
inline Art make_art(int platform, const std::string &gid, const std::string &disc, const std::string &title, const std::string &data_root,
                    bool retry_generated = false)
{
    Art a;
    const std::string dir = data_root + "/cache/covers", serial = serial_of(gid.empty() ? title : gid);
    ::mkdir((data_root + "/cache").c_str(), 0777); ::mkdir(dir.c_str(), 0777);
    a.icon = dir + "/" + serial + "_icon0.png"; a.pic = dir + "/" + serial + "_pic0.png";
    const std::string src = dir + "/" + serial + ".src";
    if (file_exists(a.icon) && file_exists(a.pic))
    {
        if (FILE *f = std::fopen(src.c_str(), "rb")) { char b[128] = ""; if (std::fgets(b, sizeof b, f)) a.source = b; std::fclose(f); }
        if (!(retry_generated && a.source == "generated" && platform != PP_CL_PSP)) return a;
        a.source.clear();
    }
    Img art, bg_art;
    if (platform == PP_CL_PS1 || platform == PP_CL_PS2)
    {
        const char *repo = platform == PP_CL_PS2 ? "ps2-covers" : "psx-covers";
        const std::string urls[2] = {std::string("https://raw.githubusercontent.com/xlenore/") + repo + "/main/covers/default/" + serial + ".jpg",
                                     std::string("https://raw.githubusercontent.com/xlenore/") + repo + "/main/covers/3d/" + serial + ".png"};
        for (int k = 0; k < 2 && art.w == 0; ++k)
        {
            std::string body;
            if (http_get(urls[k], body, 8 << 20, nullptr, 15000) != 200 || body.size() < 1024) continue;
            const std::string tmp = dir + "/" + serial + (k ? "_dl.png" : "_dl.jpg");
            if (write_all(tmp, body) && load_img(tmp, art)) a.source = k ? "online: 3D cover (xlenore)" : "online: cover (xlenore)";
            ::unlink(tmp.c_str());
        }
        bg_art = art;
    }
    else if (platform == PP_CL_PSP && !disc.empty())
    {   // the disc's own art
        const std::string ic = dir + "/" + serial + "_disc_icon.png", pc = dir + "/" + serial + "_disc_pic.png";
        if (pp_classic_extract_file(disc.c_str(), "PSP_GAME/ICON0.PNG", ic.c_str(), 4u << 20) == 0 && load_img(ic, art)) a.source = "disc: PSP_GAME/ICON0.PNG";
        if (pp_classic_extract_file(disc.c_str(), "PSP_GAME/PIC1.PNG", pc.c_str(), 8u << 20) == 0) load_img(pc, bg_art);
        ::unlink(ic.c_str()); ::unlink(pc.c_str());
        if (bg_art.w == 0) bg_art = art;
    }
    Img icon, pic;
    if (art.w)
    {
        icon = icon_from_cover(art);
        pic = background_from(bg_art.w ? bg_art : art);
    }
    else
    {
        icon = generated_icon(platform, title.empty() ? serial : title, serial, app_font("montserrat-medium.huifont"), app_font("bebas.huifont"));
        pic = generated_background(platform);
        a.source = "generated";
    }
    if (!write_all(a.icon, png(icon)) || !write_all(a.pic, png(pic))) { a.icon.clear(); a.pic.clear(); return a; }
    write_all(src, a.source);
    return a;
}

} // namespace psplay::cover
