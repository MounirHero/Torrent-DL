# v7.69 (a): Shop - memoria, caricamento e artwork
# Memoria: ogni cambio di sezione (L1/R1) avviava un thread che leggeva e analizzava il
# catalogo; sfogliando in fretta, sei analisi giravano IN PARALLELO, ciascuna con il file
# intero piu' l'albero cJSON (misurato: ~2,2 volte il file). Ora:
#  - un'analisi alla volta; una richiesta superata da un cambio di sezione non legge ne'
#    analizza nulla
#  - i cataloghi locali oltre 64 MB vengono rifiutati con un messaggio invece di esaurire la
#    memoria
# Artwork: ogni titolo puo' avere un'immagine di sfondo (background, backgroundImage, fanart,
# backdrop, hero, keyArt, wallpaper, splash, screenshots...); se manca, la copertina.
# Disegnata a schermo intero, ritagliata al centro e velata, dietro la griglia (titolo
# evidenziato) e dietro la pagina del titolo.
# Catalogo piu' completo: genere, editore/sviluppatore, data di uscita, valutazione e lingue
# entrano nella descrizione quando presenti.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)

c = load('src/psplay/catalog_parse.hpp')
c = rep(c, '''    std::string name, desc, poster;
    std::vector<std::pair<std::string, std::string>> links; // etichetta, url''',
    '''    std::string name, desc, poster;
    std::string background; // v7.69: artwork di sfondo (vuoto se il catalogo non lo ha)
    std::vector<std::pair<std::string, std::string>> links; // etichetta, url''')
c = rep(c, '''inline std::string image(const cJSON *o)
{
    static const char *const keys[] = {"cover", "poster", "icon", "image", "img", "thumbnail", "thumb",
                                       "artwork", "coverUrl", "iconUrl", "boxart", "banner", "hero"};
    if (!cJSON_IsObject(o))
        return "";
    for (const char *k : keys)''', '''inline std::string image_from(const cJSON *o, std::initializer_list<const char *> keys)
{
    if (!cJSON_IsObject(o))
        return "";
    for (const char *k : keys)''')
c = rep(c, '''    return "";
}
inline std::string host_of(const std::string &u)''', '''    return "";
}
inline std::string image(const cJSON *o)
{
    return image_from(o, {"cover", "poster", "icon", "image", "img", "thumbnail", "thumb", "artwork",
                          "coverUrl", "iconUrl", "boxart", "banner", "hero"});
}
// v7.69: immagine larga da usare come sfondo
inline std::string background(const cJSON *o)
{
    return image_from(o, {"background", "backgroundImage", "background_image", "backgroundUrl", "bg",
                          "fanart", "backdrop", "heroImage", "hero", "keyArt", "keyart", "key_art",
                          "wallpaper", "splash", "screenshots", "screenshot", "banner"});
}
inline std::string host_of(const std::string &u)''')
c = rep(c, '''        it.poster = image(e);''', '''        it.poster = image(e);
        it.background = background(e);
        if (it.background == it.poster)
            it.background.clear(); // la copertina fa gia' da ripiego''')
c = rep(c, '''        add(human_size(sz));''', '''        add(human_size(sz));
        // v7.69: dati in piu', quando il catalogo li ha
        add(field(e, {"genre", "genres", "category", "categories"}));
        add(field(e, {"publisher", "developer", "studio"}));
        add(field(e, {"releaseDate", "release_date", "released", "release", "year"}));
        add(field(e, {"rating", "score", "metacritic"}));
        add(field(e, {"languages", "language", "lang"}));''')
if '#include <initializer_list>' not in c:
    c = rep(c, '#include <cstring>\n', '#include <cstring>\n#include <initializer_list>\n')
save('src/psplay/catalog_parse.hpp', c)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        std::string poster;
        std::vector<std::pair<std::string, std::string>> mirrors; // v6.0
    };''', '''        std::string poster;
        std::vector<std::pair<std::string, std::string>> mirrors; // v6.0
        std::string bg; // v7.69: artwork di sfondo (se il catalogo lo ha)
    };''')
s = rep(s, '''                it.poster = c.poster;
                it.url = c.links.empty() ? std::string() : c.links[0].second;''', '''                it.poster = c.poster;
                it.bg = c.background;
                it.url = c.links.empty() ? std::string() : c.links[0].second;''')
s = rep(s, '''        if (url.rfind("file://", 0) == 0)
        {
            source = "file locale";
            return read_whole(url.substr(7), body);
        }''', '''        if (url.rfind("file://", 0) == 0)
        {
            source = "file locale";
            struct stat fst {};
            if (::stat(url.c_str() + 7, &fst) == 0 && fst.st_size > (64LL << 20))
            {
                source = "file troppo grande (oltre 64 MB)"; // v7.69: meglio un avviso che la memoria finita
                return false;
            }
            return read_whole(url.substr(7), body);
        }''')
s = rep(s, '''        ShopReq *r = static_cast<ShopReq *>(arg);
        std::string body, source;
        const bool ok = fetch_cached(r->url, r->cache, 12 * 3600, body, source);
        std::vector<StoreItem> items;
        if (ok)
            shop_parse(body, items);''', '''        ShopReq *r = static_cast<ShopReq *>(arg);
        // v7.69: un catalogo alla volta; le richieste superate da un cambio di sezione non
        // leggono ne' analizzano nulla (prima giravano tutte insieme: memoria a picchi)
        static pthread_mutex_t one_at_a_time = PTHREAD_MUTEX_INITIALIZER;
        ::pthread_mutex_lock(&one_at_a_time);
        if (r->gen != shop_gen_.load())
        {
            ::pthread_mutex_unlock(&one_at_a_time);
            PPL_I("shop", "%s: richiesta superata, saltata", r->name.c_str());
            delete r;
            return nullptr;
        }
        std::string body, source;
        const bool ok = fetch_cached(r->url, r->cache, 12 * 3600, body, source);
        std::vector<StoreItem> items;
        if (ok && r->gen == shop_gen_.load())
            shop_parse(body, items);
        ::pthread_mutex_unlock(&one_at_a_time);''')

# sfondo: aiuto di disegno
s = rep(s, '''    void draw_shop(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};''', '''    // v7.69: artwork a schermo intero, ritagliato al centro e velato
    void draw_backdrop(gfx::DrawList &list, const std::string &url, float alpha) const
    {
        if (url.empty())
            return;
        int w = 0, h = 0;
        const std::uint32_t t = psplay::CoverCache::get().texture(url, &w, &h);
        if (!t || w <= 0 || h <= 0)
            return;
        const float ar = static_cast<float>(w) / static_cast<float>(h), sr = 1920.0f / 1080.0f;
        gfx::Rect uv = gfx::kFullUv;
        if (ar > sr)
        {
            const float u = sr / ar;
            uv = {(1.0f - u) * 0.5f, 0.0f, u, 1.0f};
        }
        else
        {
            const float v = ar / sr;
            uv = {0.0f, (1.0f - v) * 0.5f, 1.0f, v};
        }
        list.image(t, {0, 0, 1920, 1080}, uv, kWhite.with_alpha(alpha), 0.0f);
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x05070f, 0.55f));
    }
    static const std::string &shop_art(const StoreItem &it)
    {
        return it.bg.empty() ? it.poster : it.bg;
    }

    void draw_shop(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};
        {
            const int f = shop_grid_.focus(); // v7.69: artwork del titolo evidenziato
            if (f >= 0 && f < static_cast<int>(shop_items_.size()))
                draw_backdrop(list, shop_art(shop_items_[static_cast<std::size_t>(f)]), 0.55f);
        }''')
s = rep(s, '''        const ui::Fonts &fonts = context_.fonts;
        page_header(list, "Shop", T("Title details", "Dettagli titolo"));
        if (shop_item_idx_ < 0 || shop_item_idx_ >= static_cast<int>(shop_items_.size()))
            return;''', '''        const ui::Fonts &fonts = context_.fonts;
        // v7.69: artwork dietro la pagina del titolo (prima dell'intestazione, che resta nitida)
        if (shop_item_idx_ >= 0 && shop_item_idx_ < static_cast<int>(shop_items_.size()))
            draw_backdrop(list, shop_art(shop_items_[static_cast<std::size_t>(shop_item_idx_)]), 0.7f);
        page_header(list, "Shop", T("Title details", "Dettagli titolo"));
        if (shop_item_idx_ < 0 || shop_item_idx_ >= static_cast<int>(shop_items_.size()))
            return;''')
save('src/concepts/psplay.cpp', s)
print('patch_v769_a_shop: ok')
