# v7.82 (d): home gentile - icone e artwork dei giochi non bloccano piu' il thread UI
# game_icon usava load_texture(), che decodifica in modo SINCRONO sul thread dell'interfaccia
# (FFmpeg per i PNG non banali). Scorrendo tra i tile, ogni icona/pic0 veniva decodificata al
# volo sul main thread -> frame lenti e, prima del lock FFmpeg, crash. Ora passano dalla cache
# asincrona delle copertine (i file locali li decodificano i cover_worker), che restituisce 0
# finche' non e' pronta: il thread UI non blocca mai.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# game_icon: dalla cache asincrona invece di load_texture sincrono
s = rep(s, '''    std::uint32_t game_icon(const std::string &tid) const
    {
        std::uint32_t t = psplay::load_texture("/user/appmeta/" + tid + "/icon0.png");
        if (!t)
            t = psplay::load_texture("/user/app/" + tid + "/sce_sys/icon0.png");
        if (!t) // v7.42: copertina dal CDN (tabella ps5_art.json)
            if (const GameArt *a = game_art(tid))
                if (!a->cover.empty())
                    t = psplay::CoverCache::get().texture(a->cover);
        return t;
    }''', '''    // v7.82: tutto dalla cache asincrona (i file locali li decodificano i cover_worker).
    // Ritorna 0 finche' non e' pronta: il thread UI non blocca mai (niente frame lenti/crash
    // scorrendo i tile). Il percorso locale che esiste lo decide una volta per titolo.
    std::uint32_t game_icon(const std::string &tid) const
    {
        auto &cc = psplay::CoverCache::get();
        auto it = icon_src_.find(tid);
        if (it == icon_src_.end())
        {
            std::string src;
            struct stat st {};
            for (const std::string &p : {"/user/appmeta/" + tid + "/icon0.png",
                                         "/user/app/" + tid + "/sce_sys/icon0.png"})
                if (src.empty() && ::stat(p.c_str(), &st) == 0 && st.st_size > 0)
                    src = p;
            if (src.empty())
                if (const GameArt *a = game_art(tid))
                    if (!a->cover.empty())
                        src = a->cover; // url remoto: la cache lo scarica
            it = icon_src_.emplace(tid, src).first;
        }
        if (it->second.empty())
            return 0;
        std::uint32_t t = cc.texture_if_ready(it->second);
        if (!t)
            t = cc.texture(it->second); // mette in coda (worker), non blocca
        return t;
    }
    mutable std::map<std::string, std::string> icon_src_;''')
save('src/concepts/psplay.cpp', s)
print('patch_v782_d_home_gentle: ok')
