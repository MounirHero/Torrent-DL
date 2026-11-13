# v7.82 (b): scorrimento gentile per gli sfondi (catalogo, pagina titolo, home)
#  - un gestore "backdrop" tiene l'URL mostrato e quello richiesto
#  - richiede il nuovo sfondo UNA volta (non ogni frame), e lo mostra SOLO quando e' pronto,
#    con una dissolvenza; nel frattempo resta visibile quello vecchio: niente piu' vuoto
#  - durante lo scorrimento veloce non si forza alcuna decodifica: si usa texture_if_ready
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

# --- cover_cache: richiesta HD non bloccante + versione if_ready ---
c = load('src/psplay/cover_cache.hpp')
c = rep(c, '''    // v7.71: versione grande (sfondi). Chiave "hd|<url>", stesso file su disco.
    std::uint32_t texture_hd(const std::string &url, int *w = nullptr, int *h = nullptr)
    {
        return url.empty() ? 0 : texture("hd|" + url, w, h);
    }''', '''    // v7.71: versione grande (sfondi). Chiave "hd|<url>", stesso file su disco.
    std::uint32_t texture_hd(const std::string &url, int *w = nullptr, int *h = nullptr)
    {
        return url.empty() ? 0 : texture("hd|" + url, w, h);
    }
    // v7.82: la versione HD solo se gia' pronta (non mette in coda, non blocca).
    std::uint32_t texture_hd_if_ready(const std::string &url, int *w = nullptr, int *h = nullptr)
    {
        if (url.empty())
            return 0;
        lock();
        const auto it = map_.find("hd|" + url);
        std::uint32_t t = 0;
        if (it != map_.end() && it->second.state == State::ready)
        {
            t = it->second.tex;
            if (w) *w = it->second.w;
            if (h) *h = it->second.h;
            it->second.last_use = frame_; // non farla sfrattare mentre e' in uso
        }
        unlock();
        return t;
    }
    // v7.82: assicura che l'HD sia in coda (una volta), senza restituire nulla.
    void request_hd(const std::string &url)
    {
        if (url.empty())
            return;
        if (!hd_seen_)
            hd_seen_ = true;
        const std::string key = "hd|" + url;
        lock();
        Entry &e = map_[key];
        e.last_use = frame_;
        if (e.state == State::none || e.state == State::failed)
            request_locked(key, e, true);
        unlock();
    }''')
save('src/psplay/cover_cache.hpp', c)

# --- psplay.cpp: gestore backdrop e riscrittura di draw_backdrop ---
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void draw_backdrop(gfx::DrawList &list, const std::string &url, float alpha) const
    {
        if (url.empty())
            return;
        int w = 0, h = 0;
        // v7.71: versione HD; finche' non e' pronta, quella piccola (gia' in cache dalla griglia)
        std::uint32_t t = psplay::CoverCache::get().texture_hd(url, &w, &h);
        if (!t || w <= 0 || h <= 0)
            t = psplay::CoverCache::get().texture(url, &w, &h);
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
        // v7.71: sfumature come negli store moderni: scuro a sinistra (testo) e in basso
        const Color dark = Color::rgb(0x07080b);
        list.gradient_rect_h({0, 0, 1300, 1080}, 0, dark.with_alpha(0.92f), dark.with_alpha(0.0f));
        list.gradient_rect({0, 560, 1920, 520}, 0, dark.with_alpha(0.0f), dark.with_alpha(0.95f));
        list.gradient_rect({0, 0, 1920, 220}, 0, dark.with_alpha(0.7f), dark.with_alpha(0.0f));
    }''', '''    // v7.82: stato del backdrop "gentile". Lo sfondo cambia solo quando il nuovo e' pronto,
    // con una dissolvenza; nel frattempo resta quello vecchio (niente vuoto durante lo scroll).
    struct Backdrop
    {
        std::string shown;   // url attualmente visibile (gia' pronto)
        std::string wanted;  // url richiesto per ultimo
        std::uint32_t tex = 0;
        int w = 0, h = 0;
        std::uint32_t prev_tex = 0; // la texture precedente, che sfuma via
        int pw = 0, ph = 0;
        float fade = 1.0f;   // 0..1 avanzamento della dissolvenza verso 'shown'
    };
    mutable Backdrop bd_;

    void backdrop_blit(gfx::DrawList &list, std::uint32_t t, int w, int h, float alpha) const
    {
        if (!t || w <= 0 || h <= 0 || alpha <= 0.0f)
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
    }

    void draw_backdrop(gfx::DrawList &list, const std::string &url, float alpha) const
    {
        auto &cc = psplay::CoverCache::get();
        // cambio di destinazione: richiedi il nuovo HD una volta, ma NON togliere il vecchio
        if (url != bd_.wanted)
        {
            bd_.wanted = url;
            if (!url.empty())
                cc.request_hd(url); // mettila in coda senza bloccare
        }
        // se il nuovo e' pronto e diverso da quello mostrato, promuovilo con dissolvenza
        if (!bd_.wanted.empty() && bd_.wanted != bd_.shown)
        {
            int w = 0, h = 0;
            std::uint32_t t = cc.texture_hd_if_ready(bd_.wanted, &w, &h);
            if (!t) // HD non ancora pronta: prova la piccola (gia' in cache dalla griglia)
                t = cc.texture_if_ready(bd_.wanted);
            if (t)
            {
                bd_.prev_tex = bd_.tex; bd_.pw = bd_.w; bd_.ph = bd_.h;
                bd_.tex = t; bd_.w = w > 0 ? w : 1920; bd_.h = h > 0 ? h : 1080;
                bd_.shown = bd_.wanted;
                bd_.fade = bd_.prev_tex ? 0.0f : 1.0f; // se non c'era nulla prima, niente dissolvenza
            }
        }
        // avanza la dissolvenza
        if (bd_.fade < 1.0f)
            bd_.fade = std::min(1.0f, bd_.fade + 0.08f);
        // disegna: prima il precedente che svanisce, poi il corrente che entra
        if (bd_.fade < 1.0f && bd_.prev_tex)
            backdrop_blit(list, bd_.prev_tex, bd_.pw, bd_.ph, alpha * (1.0f - bd_.fade));
        if (bd_.tex)
            backdrop_blit(list, bd_.tex, bd_.w, bd_.h, alpha * bd_.fade);
        // niente da mostrare ancora: lascia lo sfondo dietro (nessun vuoto forzato)
        if (!bd_.tex)
            return;
        // sfumature come negli store moderni: scuro a sinistra (testo) e in basso
        const Color dark = Color::rgb(0x07080b);
        list.gradient_rect_h({0, 0, 1300, 1080}, 0, dark.with_alpha(0.92f), dark.with_alpha(0.0f));
        list.gradient_rect({0, 560, 1920, 520}, 0, dark.with_alpha(0.0f), dark.with_alpha(0.95f));
        list.gradient_rect({0, 0, 1920, 220}, 0, dark.with_alpha(0.7f), dark.with_alpha(0.0f));
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v782_b_backdrop_gentle: ok')
