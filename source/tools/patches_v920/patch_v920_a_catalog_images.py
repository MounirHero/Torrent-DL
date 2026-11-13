# v9.20 (a): universal catalog reader - covers for every catalog layout (user's item 3). Measured on 12 reference
#  catalogs (evoX apps/pkg/homebrew; the excluded pegasus-dl/blackbox ones used ONLY as structure references; the user's
#  "Catalogo Giochi Unificato"): the reader already found 100% of the entries and links in all of them, but 0 covers in
#  the pegasus layout (3046 entries: "posterUrl"). Now image keys match normalised (posterUrl = poster_url = poster-url)
#  with the names seen in real catalogs, and when no known key exists the first image-looking URL of the entry is used
#  (an http(s) URL ending in an image extension, or under an image-like key; nested objects too, never link lists).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/psplay/catalog_parse.hpp')
c = rep(c, '''inline std::string image_from(const cJSON *o, std::initializer_list<const char *> keys)
{
    if (!cJSON_IsObject(o))
        return "";
    for (const char *k : keys)
        for (const cJSON *c = o->child; c; c = c->next)
        {
            if (!c->string || lower(c->string) != lower(k))
                continue;''', '''// v9.20: key names compared without case, '_', '-' or spaces (posterUrl = poster_url = Poster-URL)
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
                continue;''')
c = rep(c, '''inline std::string image(const cJSON *o)
{
    return image_from(o, {"cover", "poster", "icon", "image", "img", "thumbnail", "thumb", "artwork",
                          "coverUrl", "iconUrl", "boxart", "banner", "hero"});
}''', '''// v9.20: an image-looking URL anywhere in the entry - last resort when no known key matched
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
inline std::string image(const cJSON *o)
{
    std::string u = image_from(o, {"cover", "coverUrl", "coverImage", "coverArt", "poster", "posterUrl", "originalPosterUrl",
                                   "boxart", "boxartUrl", "icon", "iconUrl", "icon0", "image", "imageUrl", "images", "img",
                                   "imgUrl", "thumbnail", "thumbnailUrl", "thumb", "thumbUrl", "artwork", "picture", "pic",
                                   "coverFallback", "banner", "hero", "logo"});
    if (u.empty())
        u = image_guess(o);
    return u;
}''')
save('src/psplay/catalog_parse.hpp', c)
print('patch_v920_a_catalog_images: ok')
