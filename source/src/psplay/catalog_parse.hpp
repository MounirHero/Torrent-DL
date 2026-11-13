// PS Play Native GL v7.60 - lettore tollerante dei cataloghi dell'utente.
//
// I cataloghi (PS5.json, PS4.json, PS3.json, PS2.json, PS1.json, EVOX.json) li mette l'utente
// e possono avere forme diverse. Invece di riconoscere pochi formati precisi, il lettore:
//  1. trova la LISTA degli elementi: la radice se e' un array, altrimenti l'array di oggetti
//     piu' grande entro due livelli (games, items, packages, entries, catalog, data, ...);
//  2. per ogni elemento cerca, con nomi alternativi e senza badare a maiuscole:
//     titolo, descrizione, immagine (anche dentro un oggetto o un array), dimensione, Title ID,
//     versione e regione;
//  3. raccoglie i LINK a qualunque profondita' (url, link, download, mirrors, files[],
//     releases[], pageUrl, magnet...), scartando immagini e pagine informative, e dando a ogni
//     link un'etichetta presa dall'oggetto che lo contiene (nome del mirror, host, formato).
// Un elemento senza titolo o senza alcun link viene saltato.
#pragma once

#include "ppcore/cJSON.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace psplay
{
namespace catalog
{

struct Item
{
    std::string name, desc, poster;
    std::string avatar;     // v9.56: creator's GitHub picture (shown next to the name)
    std::string background; // v7.69: artwork di sfondo (vuoto se il catalogo non lo ha)
    std::vector<std::pair<std::string, std::string>> links; // etichetta, url
};

inline std::string lower(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
inline bool is_url(const char *s)
{
    return s && (std::strncmp(s, "http://", 7) == 0 || std::strncmp(s, "https://", 8) == 0 ||
                 std::strncmp(s, "magnet:", 7) == 0);
}
inline bool is_image_url(const std::string &u)
{
    std::string l = lower(u);
    const std::size_t q = l.find_first_of("?#");
    if (q != std::string::npos)
        l.resize(q);
    for (const char *e : {".png", ".jpg", ".jpeg", ".webp", ".gif", ".bmp", ".svg", ".ico"})
    {
        const std::size_t n = std::strlen(e);
        if (l.size() > n && l.compare(l.size() - n, n, e) == 0)
            return true;
    }
    return false;
}
// chiavi che contengono immagini o pagine informative: mai link di download
inline bool key_is_not_download(const std::string &k)
{
    const std::string l = lower(k);
    for (const char *w : {"cover", "poster", "icon", "image", "img", "thumb", "art", "banner", "hero",
                          "background", "screenshot", "logo", "website", "homepage", "store",
                          "trailer", "youtube", "avatar", "source", "wiki", "info", "metadata"})
        if (l.find(w) != std::string::npos)
            return true;
    return false;
}
// primo testo non vuoto fra chiavi alternative (senza badare a maiuscole)
inline std::string field(const cJSON *o, std::initializer_list<const char *> keys)
{
    if (!cJSON_IsObject(o))
        return "";
    for (const char *k : keys)
        for (const cJSON *c = o->child; c; c = c->next)
            if (c->string && lower(c->string) == lower(k))
            {
                if (cJSON_IsString(c) && c->valuestring && c->valuestring[0])
                    return c->valuestring;
                if (cJSON_IsNumber(c))
                {
                    char b[32];
                    std::snprintf(b, sizeof(b), "%.0f", c->valuedouble);
                    return b;
                }
            }
    return "";
}
inline double number(const cJSON *o, std::initializer_list<const char *> keys)
{
    if (!cJSON_IsObject(o))
        return -1;
    for (const char *k : keys)
        for (const cJSON *c = o->child; c; c = c->next)
            if (c->string && lower(c->string) == lower(k))
            {
                if (cJSON_IsNumber(c))
                    return c->valuedouble;
                if (cJSON_IsString(c) && c->valuestring)
                {
                    double v = 0;
                    char unit[8] = {0};
                    if (std::sscanf(c->valuestring, "%lf %7s", &v, unit) >= 1)
                    {
                        const std::string u = lower(unit);
                        if (u[0] == 'g') v *= 1e9;
                        else if (u[0] == 'm') v *= 1e6;
                        else if (u[0] == 'k') v *= 1e3;
                        else if (u[0] == 't') v *= 1e12;
                        return v;
                    }
                }
            }
    return -1;
}
// immagine: testo, oppure oggetto con url, oppure array (primo elemento valido)
// v9.20: key names compared without case, '_', '-' or spaces (posterUrl = poster_url = Poster-URL)
inline std::string norm_key(const char *k)
{
    std::string s;
    for (const char *p = k; p && *p; ++p)
        if (*p != '_' && *p != '-' && *p != ' ')
            s += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
    return s;
}
inline std::string image_from(const cJSON *o, std::initializer_list<const char *> keys)
{
    if (!cJSON_IsObject(o))
        return "";
    for (const char *k : keys)
        for (const cJSON *c = o->child; c; c = c->next)
        {
            if (!c->string || norm_key(c->string) != norm_key(k))
                continue;
            if (cJSON_IsString(c) && (is_url(c->valuestring) || std::strncmp(c->valuestring, "/app0/", 6) == 0)) // v9.25: + bundled
                return c->valuestring;
            if (cJSON_IsObject(c))
            {
                const std::string u = field(c, {"url", "src", "href", "link"});
                if (is_url(u.c_str()))
                    return u;
            }
            if (cJSON_IsArray(c))
                for (const cJSON *e = c->child; e; e = e->next)
                {
                    if (cJSON_IsString(e) && is_url(e->valuestring))
                        return e->valuestring;
                    const std::string u = field(e, {"url", "src"});
                    if (is_url(u.c_str()))
                        return u;
                }
        }
    return "";
}
// v9.20: an image-looking URL anywhere in the entry - last resort when no known key matched
inline bool imageish_key(const char *k)
{
    const std::string n = norm_key(k);
    for (const char *w : {"cover", "poster", "icon", "image", "img", "thumb", "art", "banner", "hero", "logo", "picture", "pic"})
        if (n.find(w) != std::string::npos)
            return true;
    return false;
}
inline std::string image_guess(const cJSON *o, int depth = 0)
{
    if (!cJSON_IsObject(o) || depth > 2)
        return "";
    for (const cJSON *c = o->child; c; c = c->next) // this level first
        if (c->string && cJSON_IsString(c) && is_url(c->valuestring) &&
            (is_image_url(c->valuestring) || imageish_key(c->string)))
        {
            const std::string l = lower(c->valuestring);
            if (l.find(".pkg") == std::string::npos && l.find(".zip") == std::string::npos)
                return c->valuestring;
        }
    for (const cJSON *c = o->child; c; c = c->next) // then nested objects (never the link lists)
        if (c->string && cJSON_IsObject(c))
        {
            const std::string n = norm_key(c->string);
            if (n.find("link") != std::string::npos || n.find("download") != std::string::npos || n.find("mirror") != std::string::npos)
                continue;
            const std::string u = image_guess(c, depth + 1);
            if (!u.empty())
                return u;
        }
    return "";
}
// v9.20: GitHub picture of a project's owner from one of its URLs ("" when not a github.com project URL)
inline std::string github_avatar(const std::string &u)
{
    for (const char *h : {"://github.com/", "://www.github.com/", "://raw.githubusercontent.com/"})
    {
        const std::size_t p = u.find(h);
        if (p == std::string::npos)
            continue;
        const std::size_t s = p + std::strlen(h), e = u.find('/', s);
        const std::string owner = u.substr(s, e == std::string::npos ? std::string::npos : e - s);
        if (owner.empty() || owner.find_first_of("?#.") != std::string::npos || lower(owner) == "nexgen999") // v9.21: host only
            return "";
        return "https://github.com/" + owner + ".png?size=256";
    }
    return "";
}
inline std::string image(const cJSON *o)
{
    std::string u = image_from(o, {"cover", "coverUrl", "coverImage", "coverArt", "poster", "posterUrl", "originalPosterUrl",
                                   "boxart", "boxartUrl", "icon", "iconUrl", "icon0", "image", "imageUrl", "images", "img",
                                   "imgUrl", "thumbnail", "thumbnailUrl", "thumb", "thumbUrl", "artwork", "picture", "pic",
                                   "coverFallback", "banner", "hero", "logo"});
    if (u.empty())
        u = image_guess(o);
    return u;
}
// v7.69: immagine larga da usare come sfondo
inline std::string background(const cJSON *o)
{
    return image_from(o, {"background", "backgroundImage", "background_image", "backgroundUrl", "bg",
                          "fanart", "backdrop", "heroImage", "hero", "keyArt", "keyart", "key_art",
                          "wallpaper", "splash", "screenshots", "screenshot", "banner"});
}
inline std::string host_of(const std::string &u)
{
    const std::size_t p = u.find("://");
    if (p == std::string::npos)
        return u.rfind("magnet:", 0) == 0 ? "magnet" : "link";
    std::string h = u.substr(p + 3);
    h = h.substr(0, h.find_first_of("/?#:"));
    if (h.rfind("www.", 0) == 0)
        h = h.substr(4);
    return h;
}
// etichetta di un link: nome/mirror/host/formato dell'oggetto che lo contiene, o l'host
inline std::string label_for(const cJSON *parent, const std::string &url)
{
    std::string l = field(parent, {"label", "name", "mirror", "host", "provider", "server", "title"});
    const std::string fmt = field(parent, {"format", "type", "region", "version", "part"});
    if (l.empty())
        l = host_of(url);
    if (!fmt.empty() && lower(fmt) != lower(l))
        l += " \xC2\xB7 " + fmt;
    return l.size() > 48 ? l.substr(0, 48) : l;
}
inline void collect_links(const cJSON *node, const cJSON *parent, int depth, std::vector<std::pair<std::string, std::string>> &out,
                          std::set<std::string> &seen, const cJSON *item = nullptr)
{
    if (!item)
        item = node;
    if (!node || depth > 5)
        return;
    for (const cJSON *c = node->child; c; c = c->next)
    {
        const bool skip_key = c->string && key_is_not_download(c->string);
        if (cJSON_IsString(c))
        {
            if (skip_key || !is_url(c->valuestring) || is_image_url(c->valuestring))
                continue;
            if (!seen.insert(c->valuestring).second)
                continue;
            // al primo livello (l'elemento stesso) il "nome" e' il titolo del gioco: si usa il sito
            const cJSON *owner = cJSON_IsObject(node) ? node : parent;
            out.push_back({owner == item ? host_of(c->valuestring) : label_for(owner, c->valuestring), c->valuestring});
        }
        else if ((cJSON_IsObject(c) || cJSON_IsArray(c)) && !skip_key)
            collect_links(c, cJSON_IsObject(node) ? node : parent, depth + 1, out, seen, item);
    }
}
inline std::string human_size(double b)
{
    if (b <= 0)
        return "";
    char s[32];
    if (b >= 1e9)
        std::snprintf(s, sizeof(s), "%.1f GB", b / 1e9);
    else if (b >= 1e6)
        std::snprintf(s, sizeof(s), "%.0f MB", b / 1e6);
    else
        std::snprintf(s, sizeof(s), "%.0f KB", b / 1e3);
    return s;
}

// la lista degli elementi: radice array, oppure l'array di oggetti piu' grande entro 2 livelli
inline const cJSON *find_items(const cJSON *root)
{
    if (cJSON_IsArray(root))
        return root;
    const cJSON *best = nullptr;
    int best_n = 0;
    auto consider = [&](const cJSON *a) {
        if (!cJSON_IsArray(a))
            return;
        int n = 0;
        for (const cJSON *e = a->child; e; e = e->next)
            n += cJSON_IsObject(e) ? 1 : 0;
        if (n > best_n)
        {
            best_n = n;
            best = a;
        }
    };
    for (const cJSON *c = root ? root->child : nullptr; c; c = c->next)
    {
        consider(c);
        if (cJSON_IsObject(c))
            for (const cJSON *d = c->child; d; d = d->next)
                consider(d);
    }
    return best;
}

// v9.12: nexgen999 PS5-Repository-List (repos-database.json): one item per PS5 file of each repo's latest release
inline bool parse_repo_db(const cJSON *root, std::vector<Item> &out, int *total_seen)
{
    const cJSON *repos = cJSON_GetObjectItemCaseSensitive(root, "repos");
    const cJSON *cats = cJSON_GetObjectItemCaseSensitive(root, "categories");
    if (!cJSON_IsArray(repos) || !cJSON_IsArray(cats))
        return false;
    std::vector<std::pair<std::string, std::string>> cat_names; // id, readable name
    for (const cJSON *k = cats->child; k; k = k->next)
    {
        std::string n = field(k, {"name"});
        if (lower(n).rfind("ps5_", 0) == 0)
            n = n.substr(4);
        for (char &ch : n)
            if (ch == '_' || ch == '-')
                ch = ' ';
        cat_names.emplace_back(field(k, {"id"}), n);
    }
    int seen_n = 0;
    for (const cJSON *r = repos->child; r; r = r->next)
    {
        if (!cJSON_IsObject(r))
            continue;
        ++seen_n;
        const std::string cat_id = field(r, {"categoryId"});
        if (lower(cat_id).find("freeshop") != std::string::npos)
            continue; // game stores: never listed
        const cJSON *rel = cJSON_GetObjectItemCaseSensitive(r, "latestRelease");
        const cJSON *assets = cJSON_IsObject(rel) ? cJSON_GetObjectItemCaseSensitive(rel, "assets") : nullptr;
        if (!cJSON_IsArray(assets))
            continue;
        std::string cat;
        for (const auto &cn : cat_names)
            if (cn.first == cat_id)
                cat = cn.second;
        std::vector<const cJSON *> files;
        for (const cJSON *a = assets->child; a; a = a->next)
        {
            const std::string nm = lower(field(a, {"name"}));
            const std::size_t dot = nm.rfind('.');
            const std::string ext = dot == std::string::npos ? "" : nm.substr(dot + 1);
            if ((ext == "elf" || ext == "bin" || ext == "pkg" || ext == "zip" || ext == "plugin") &&
                !field(a, {"downloadUrl"}).empty())
                files.push_back(a);
        }
        const std::string repo = field(r, {"name"});
        for (const cJSON *a : files)
        {
            Item it;
            const std::string fname = field(a, {"name"});
            it.name = files.size() == 1 ? repo : repo + " (" + fname + ")";
            it.poster = field(r, {"ownerAvatar"});
            it.links.emplace_back(fname, field(a, {"downloadUrl"}));
            std::string meta;
            auto add = [&](const std::string &v) {
                if (!v.empty())
                    meta += (meta.empty() ? "" : "  \xC2\xB7  ") + v;
            };
            add(field(r, {"owner"}));
            add(field(rel, {"tagName"}));
            add(cat);
            add(human_size(number(a, {"size"})));
            const std::string d = field(r, {"description"});
            it.desc = d.empty() ? meta : meta + "\n" + d;
            out.push_back(std::move(it));
        }
    }
    if (total_seen)
        *total_seen = seen_n;
    return true;
}

inline std::vector<Item> parse(const std::string &body, int *total_seen = nullptr)
{
    std::vector<Item> out;
    cJSON *root = cJSON_Parse(body.c_str());
    if (!root)
        return out;
    if (parse_repo_db(root, out, total_seen)) // v9.12
    {
        cJSON_Delete(root);
        return out;
    }
    const cJSON *items = find_items(root);
    int seen_n = 0;
    for (const cJSON *e = items ? items->child : nullptr; e; e = e->next)
    {
        if (!cJSON_IsObject(e))
            continue;
        ++seen_n;
        Item it;
        it.name = field(e, {"title", "name", "game", "gameName", "titleName", "label", "displayName"});
        if (it.name.empty())
            continue;
        std::set<std::string> seen;
        collect_links(e, e, 0, it.links, seen);
        if (it.links.empty())
            continue;
        it.poster = image(e);
        // v9.20: the project owner's GitHub picture; v9.56: kept apart (avatar) - used as poster only when no
        // app icon arrives (PsPlay decides), and drawn next to the name
        it.avatar = github_avatar(field(e, {"source", "repo", "repository", "homepage"}));
        for (std::size_t li = 0; it.avatar.empty() && li < it.links.size(); ++li)
            it.avatar = github_avatar(it.links[li].second);
        it.background = background(e);
        if (it.background == it.poster)
            it.background.clear(); // la copertina fa gia' da ripiego
        std::string d = field(e, {"description", "desc", "summary", "tagline", "notes", "info"});
        std::string meta;
        auto add = [&](const std::string &v) {
            if (!v.empty())
                meta += (meta.empty() ? "" : "  \xC2\xB7  ") + v;
        };
        add(field(e, {"titleId", "title_id", "tid", "cusa", "ppsa", "serial", "code"}));
        add(field(e, {"region"}));
        add(field(e, {"version", "ver", "appVersion"}));
        double sz = number(e, {"size", "sizeBytes", "filesize", "fileSize", "bytes", "totalSize"});
        if (sz <= 0) // la dimensione puo' stare nella prima release/file
            for (const cJSON *c = e->child; c && sz <= 0; c = c->next)
                if (cJSON_IsArray(c) && cJSON_IsObject(c->child))
                    sz = number(c->child, {"size", "sizeBytes", "filesize", "fileSize", "bytes"});
        add(human_size(sz));
        // v7.69: dati in piu', quando il catalogo li ha
        add(field(e, {"genre", "genres", "category", "categories"}));
        add(field(e, {"publisher", "developer", "studio", "author"})); // v9.11: author (evoX)
        add(field(e, {"releaseDate", "release_date", "released", "release", "year"}));
        add(field(e, {"rating", "score", "metacritic"}));
        add(field(e, {"languages", "language", "lang"}));
        for (const auto &lk : it.links) // v9.21: files hosted in nexgen999's repository - credited as repo, not author
            if (lower(lk.second).find("github.com/nexgen999/") != std::string::npos)
            {
                add("repo nexgen999");
                break;
            }
        it.desc = meta.empty() ? d : (d.empty() ? meta : meta + "\n" + d);
        out.push_back(std::move(it));
    }
    if (total_seen)
        *total_seen = seen_n;
    cJSON_Delete(root);
    return out;
}

} // namespace catalog
} // namespace psplay
