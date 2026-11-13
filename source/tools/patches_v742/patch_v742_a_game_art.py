# v7.42: copertine e immagini panoramiche dei giochi PS5 installati
# Tabella assets/catalogs/ps5_art.json (684 titoli: Title ID -> titolo, copertina, immagine
# panoramica; SOLO immagini, nessun link di download), ricavata dai metadati pubblici del
# catalogo BlackBox (immagini su cdn.prosperopatches.com).
#  - icona di un gioco: prima quella locale (appmeta / sce_sys), altrimenti la copertina dal
#    CDN in background (webp decodificato con FFmpeg)
#  - pagina del gioco: immagine panoramica come sfondo sfumato dietro l'intestazione
import io, os, shutil, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'ps5_art.json'), os.path.join(ROOT, 'assets/catalogs/ps5_art.json'))
subprocess.check_call([sys.executable, os.path.join(ROOT, 'tools/gen_embedded_assets.py'), ROOT])

s = load('src/concepts/psplay.cpp')
s = rep(s, '''    static std::uint32_t game_icon(const std::string &tid)
    {
        std::uint32_t t = psplay::load_texture("/user/appmeta/" + tid + "/icon0.png");
        if (!t)
            t = psplay::load_texture("/user/app/" + tid + "/sce_sys/icon0.png");
        return t;
    }''', '''    std::uint32_t game_icon(const std::string &tid) const
    {
        std::uint32_t t = psplay::load_texture("/user/appmeta/" + tid + "/icon0.png");
        if (!t)
            t = psplay::load_texture("/user/app/" + tid + "/sce_sys/icon0.png");
        if (!t) // v7.42: copertina dal CDN (tabella ps5_art.json)
            if (const GameArt *a = game_art(tid))
                if (!a->cover.empty())
                    t = psplay::CoverCache::get().texture(a->cover);
        return t;
    }
    // v7.42: immagini dei giochi PS5 (Title ID -> titolo, copertina, panoramica)
    struct GameArt
    {
        std::string title, cover, hero;
    };
    const GameArt *game_art(const std::string &tid) const
    {
        if (!art_loaded_)
        {
            art_loaded_ = true;
            std::string body;
            for (const char *p : {"/app0/assets/catalogs/ps5_art.json", "/data/ps_play/ps5_art.json"})
                if (FILE *f = std::fopen(p, "rb"))
                {
                    char buf[16384];
                    std::size_t n;
                    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
                        body.append(buf, n);
                    std::fclose(f);
                    if (!body.empty())
                        break;
                }
            if (cJSON *root = cJSON_Parse(body.c_str()))
            {
                const cJSON *titles = cJSON_GetObjectItemCaseSensitive(root, "titles");
                for (const cJSON *e = titles ? titles->child : nullptr; e; e = e->next)
                {
                    GameArt a;
                    const cJSON *t = cJSON_GetObjectItemCaseSensitive(e, "t");
                    const cJSON *c = cJSON_GetObjectItemCaseSensitive(e, "c");
                    const cJSON *h = cJSON_GetObjectItemCaseSensitive(e, "h");
                    a.title = cJSON_IsString(t) ? t->valuestring : "";
                    a.cover = cJSON_IsString(c) ? c->valuestring : "";
                    a.hero = cJSON_IsString(h) ? h->valuestring : "";
                    if (e->string)
                        art_[e->string] = std::move(a);
                }
                cJSON_Delete(root);
            }
            PPL_I("games", "immagini dei titoli PS5: %zu voci", art_.size());
        }
        std::string k = tid;
        for (char &ch : k)
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        const auto it = art_.find(k);
        return it == art_.end() ? nullptr : &it->second;
    }''')
s = rep(s, '''    void draw_gamedetail(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        page_header(list, "Games", detail_title_.c_str());''', '''    void draw_gamedetail(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        // v7.42: immagine panoramica del gioco come sfondo sfumato
        if (const GameArt *a = game_art(detail_tid_))
            if (!a->hero.empty())
                if (const std::uint32_t hero = psplay::CoverCache::get().texture(a->hero))
                {
                    list.image(hero, {0, 0, gfx::kVirtualWidth, 720}, gfx::kFullUv, kWhite.with_alpha(0.42f), 0.0f);
                    list.gradient_rect({0, 360, gfx::kVirtualWidth, 360}, 0, Color::rgb(0x05070f, 0.0f), Color::rgb(0x05070f, 1.0f));
                }
        page_header(list, "Games", detail_title_.c_str());''')
s = rep(s, '''    // v7.41: riga di console 3D''', '''    // v7.42: immagini dei titoli PS5
    mutable std::map<std::string, GameArt> art_;
    mutable bool art_loaded_ = false;
    // v7.41: riga di console 3D''')
save('src/concepts/psplay.cpp', s)
print('patch_v742_a_game_art: ok')
