# v7.11: Stremio ricostruito + aggancio del nuovo motore di riproduzione
#  - Stremio (e la pagina Streaming) si aprono direttamente sul catalogo Cinemeta in griglia
#    6x2 come lo shop; sezioni con L1/R1: Film | Serie | Addon | Sottotitoli
#  - Film/Serie: cataloghi presi dal manifest dell'addon attivo (Triangolo li cambia);
#    scheda con fonti da tutti gli addon di stream; serie con stagioni ed episodi dal meta
#  - Addon: elenco con funzioni (catalogo/stream/sottotitoli), attiva, rimuovi (con
#    conferma), aggiungi (noti o URL manuale); salvati in <root>/stremio/addons.txt
#  - Sottotitoli: acceso/spento, lingua, dimensione (4), traduzione automatica e lingua di
#    destinazione (16); motore = pp_subtrans dell'ELF (Google gtx, lingua di partenza
#    rilevata automaticamente); salvati in <root>/stremio/subs.cfg
#  - riproduzione col nuovo motore (src/psplay/video_engine*.hpp): sottotitoli dagli addon
#    (OpenSubtitles v3), tracce interne, SRT accanto ai file locali, traduzione
#    pre-caricata sulle battute in arrivo; Cerchio dal player torna a Stremio
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
P = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(P, encoding='utf-8').read()

def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:80], s.count(old))
    s = s.replace(old, new)

def cut(start, end, new):
    global s
    assert s.count(start) == 1 and s.count(end) == 1, (start[:60], s.count(start), end[:60], s.count(end))
    a, b = s.find(start), s.find(end)
    assert a < b
    s = s[:a] + new + s[b:]

# ------------------------------------------------------------------ dispatch
rep('''            case Page::stremio:
                draw_stremio(list);
                if (stro_addons_)
                    draw_stro_addons(list);
                break;''', '''            case Page::stremio:
                draw_streaming(list); // v7.11: stessa pagina di Streaming
                break;''')
rep('''        case Page::stremio:
            update_stremio(input, feedback);
            break;''', '''        case Page::stremio:
            update_streaming(input, feedback); // v7.11
            break;''')
rep('''            page_ = Page::stremio;
            page_accent_ = s.accent;
            apply_palette(false);
            load_stremio();''', '''            page_ = Page::stremio;
            page_accent_ = s.accent;
            apply_palette(false);
            stream_detail_ = false; // v7.11: la pagina parte da sola sul catalogo Cinemeta
            if (!sx_init_)
                sx_init();''')
rep('''            stream_detail_ = false;
            if (stream_items_.empty() && !stream_busy_)
                stream_select(stream_pos_); // v7.10: Cinemeta
            stream_grid_.enter();''', '''            stream_detail_ = false;
            if (!sx_init_)
                sx_init(); // v7.11: addon + catalogo Cinemeta
            stream_grid_.enter();''')

# Cerchio dal player: se la riproduzione e' partita da Stremio si torna li'
rep('''                playing_ = false;
                close_page(feedback);
            }
            else if (page_ == Page::catalog)''', '''                playing_ = false;
                if (sx_return_)
                {
                    sx_return_ = false; // v7.11: si torna alla scheda Stremio
                    page_ = sx_return_page_;
                    apply_palette(false);
                    feedback.play(audio::Cue::back, 0.8f);
                }
                else
                    close_page(feedback);
            }
            else if (page_ == Page::catalog)''')

# suggerimenti
cut('''        case Page::streaming:
            if (stream_detail_)''', '''        default:
            break;
        }
        add(B::circle, "Indietro");''', '''        case Page::streaming:
        case Page::stremio:
            stremio_hints(h, status, status_col);
            return;
''')

# ------------------------------------------------------------------ sottotitoli: motore + traduzione
cut('''    void draw_subtitles(gfx::DrawList &list) const
''', '''    // ---------------- v5.3: repo cheats/saves ----------------''', r'''    // v7.11: battute dal motore (tracce interne, addon, SRT) alla posizione reale del
    // video, traduzione dal traduttore dell'ELF, piu' righe, 4 dimensioni
    void draw_subtitles(gfx::DrawList &list) const
    {
        if (!subtitles_)
            return;
        std::string text;
        if (video_.active())
            video_.subtitle_at(video_.position(), text);
        else
            for (const SrtCue &c : subs_)
                if (play_time_ >= c.t0 && play_time_ <= c.t1)
                {
                    text = c.text;
                    break;
                }
        if (text.empty())
            return;
        if (sub_translate_ && pp_subtrans_enabled())
        {
            static char tr[2048];
            if (pp_subtrans_lookup(text.c_str(), tr, sizeof(tr)) == 1 && tr[0])
                text = tr;
        }
        const ui::Fonts &fonts = context_.fonts;
        static const float kSz[4] = {24.0f, 32.0f, 42.0f, 54.0f};
        const float fs = kSz[std::clamp(sub_size_, 0, 3)];
        std::vector<std::string> lines;
        std::size_t at = 0;
        while (at <= text.size() && lines.size() < 4)
        {
            const std::size_t nl = text.find('\n', at);
            lines.push_back(text.substr(at, nl == std::string::npos ? std::string::npos : nl - at));
            if (nl == std::string::npos)
                break;
            at = nl + 1;
        }
        float y = 1010.0f - static_cast<float>(lines.size()) * (fs + 14.0f);
        for (const std::string &l : lines)
        {
            if (l.empty())
                continue;
            const float w = fonts.semibold.measure(l.c_str(), fs) + 40;
            const float x = (gfx::kVirtualWidth - w) * 0.5f;
            list.rounded_rect({x, y, w, fs + 14}, 10, Color::rgb(0x000000, 0.62f));
            ui::text(list, fonts.semibold, l.c_str(), gfx::kVirtualWidth * 0.5f, y + fs * 0.82f + 4, fs,
                     kWhite, gfx::Align::center);
            y += fs + 14.0f;
        }
    }

    // SRT accanto a un file locale -> anche al motore (che segue la posizione reale)
    void push_local_subs()
    {
        if (subs_.empty() || !video_.active())
            return;
        std::vector<psplay::SubCue> cues;
        cues.reserve(subs_.size());
        for (const SrtCue &c : subs_)
            cues.push_back({c.t0, c.t1, c.text});
        video_.load_external_subtitles(std::move(cues), "file .srt accanto al video");
    }

''')
# le due chiamate hanno indentazione diversa: il "\n" iniziale le distingue
rep('''\n                subtitles_for(media_path_);\n''', '''\n                subtitles_for(media_path_);
                push_local_subs(); // v7.11\n''')
rep('''        if (playing_ && subtitles_ && !media_path_.empty() && media_path_ != sub_for_)
            subtitles_for(media_path_);\n''', '''        if (playing_ && subtitles_ && !media_path_.empty() && media_path_ != sub_for_)
        {
            subtitles_for(media_path_);
            push_local_subs(); // v7.11
        }\n''')

# pre-traduzione delle battute in arrivo (il traduttore lavora sul suo thread)
rep('''        psplay::CoverCache::get().pump(3);''', '''        psplay::CoverCache::get().pump(3);
        if (playing_ && video_.active() && subtitles_ && sub_translate_ && pp_subtrans_enabled())
        {
            sx_trans_tick_ += dt;
            if (sx_trans_tick_ > 0.7f)
            {
                sx_trans_tick_ = 0.0f;
                for (const std::string &t : video_.upcoming_subtitles(video_.position(), 25.0))
                    pp_subtrans_request(t.c_str());
            }
        }''')

# impostazioni sottotitoli all'avvio
rep('''                subtitles_ = std::clamp(a, 0, 1);
                sub_lang_ = std::clamp(b, 0, 4);
                sub_translate_ = std::clamp(c, 0, 1);
            }
            std::fclose(f);
        }''', '''                subtitles_ = std::clamp(a, 0, 1);
                sub_lang_ = std::clamp(b, 0, 4);
                sub_translate_ = std::clamp(c, 0, 1);
            }
            std::fclose(f);
        }
        sx_load_subs(); // v7.11: dimensione e lingua di traduzione''')

# ------------------------------------------------------------------ blocco Stremio
cut('''    // ================= v7.10: streaming (Cinemeta) =================
''', '''    // ---------------- vecchio helper di scorrimento ----------------
''', r'''    // ================= v7.11: Stremio (Cinemeta, addon, sottotitoli) =================

    struct SxCat
    {
        std::string type, id, name;
    };
    struct SxAddon
    {
        std::string url, base, name;
        bool has_catalog = false, has_stream = false, has_subs = false, has_meta = false;
        std::vector<SxCat> cats;
        int state = 0; // 0 in caricamento, 1 pronto, -1 non raggiungibile
    };
    struct StreamItem
    {
        std::string id, type, name, poster, year, rating, genres, desc;
    };
    struct SxStream
    {
        std::string label, detail, url, info_hash, addon;
    };
    struct SxEpisode
    {
        int season = 0, episode = 0;
        std::string id, title;
    };
    struct SxJob
    {
        int kind, gen, a;
        std::string url, cache;
        int ttl;
    };
    struct SxResult
    {
        int kind, gen, a;
        bool ok;
        std::string body, source;
    };
    enum : int
    {
        kSxManifest = 1,
        kSxCatalog,
        kSxMeta,
        kSxStreams,
        kSxSubList,
        kSxSubFile,
    };
    static constexpr const char *kSxLangNames[5] = {"Italiano", "Inglese", "Spagnolo", "Francese",
                                                    "Tedesco"};
    static constexpr const char *kSxLang3[5][2] = {{"ita", "it"}, {"eng", "en"}, {"spa", "es"},
                                                   {"fre", "fr"}, {"ger", "de"}};
    // indici del traduttore dell'ELF (pp_subtrans): 1 = it ... 16 = hu
    static constexpr const char *kSxTransNames[17] = {
        "", "Italiano", "Inglese", "Spagnolo", "Francese", "Tedesco", "Portoghese", "Olandese",
        "Polacco", "Russo", "Ucraino", "Greco", "Svedese", "Ceco", "Turco", "Rumeno", "Ungherese"};
    static constexpr const char *kSxSizes[4] = {"Piccola", "Media", "Grande", "Molto grande"};

    static std::string jstr(cJSON *o, const char *key)
    {
        cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
        if (cJSON_IsString(v) && v->valuestring)
            return v->valuestring;
        if (cJSON_IsNumber(v))
        {
            char b[32];
            std::snprintf(b, sizeof(b), "%g", v->valuedouble);
            return b;
        }
        return "";
    }
    static int jint(cJSON *o, const char *key)
    {
        cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
        return cJSON_IsNumber(v) ? v->valueint : 0;
    }
    static std::string first_line(const std::string &t)
    {
        const std::size_t nl = t.find('\n');
        return nl == std::string::npos ? t : t.substr(0, nl);
    }

    static void stream_parse(const std::string &body, std::vector<StreamItem> &out)
    {
        cJSON *root = cJSON_Parse(body.c_str());
        cJSON *metas = root ? cJSON_GetObjectItemCaseSensitive(root, "metas") : nullptr;
        if (cJSON_IsArray(metas))
        {
            const int n = cJSON_GetArraySize(metas);
            for (int i = 0; i < n; ++i)
            {
                cJSON *m = cJSON_GetArrayItem(metas, i);
                StreamItem it;
                it.id = jstr(m, "id");
                it.type = jstr(m, "type");
                it.name = jstr(m, "name");
                it.poster = jstr(m, "poster");
                it.year = jstr(m, "releaseInfo");
                it.rating = jstr(m, "imdbRating");
                it.desc = jstr(m, "description");
                cJSON *g = cJSON_GetObjectItemCaseSensitive(m, "genres");
                if (!cJSON_IsArray(g))
                    g = cJSON_GetObjectItemCaseSensitive(m, "genre");
                for (int k = 0; cJSON_IsArray(g) && k < cJSON_GetArraySize(g) && k < 3; ++k)
                {
                    cJSON *gi = cJSON_GetArrayItem(g, k);
                    if (cJSON_IsString(gi) && gi->valuestring)
                        it.genres += std::string(it.genres.empty() ? "" : ", ") + gi->valuestring;
                }
                if (!it.name.empty() && !it.id.empty())
                    out.push_back(std::move(it));
            }
        }
        cJSON_Delete(root);
    }

    static void *sx_worker(void *arg)
    {
        SxJob *j = static_cast<SxJob *>(arg);
        SxResult r{j->kind, j->gen, j->a, false, {}, {}};
        if (j->ttl > 0)
            r.ok = fetch_cached(j->url, j->cache, j->ttl, r.body, r.source);
        else
        {
            r.ok = psplay::http_get(j->url, r.body, 8 << 20) == 200 && !r.body.empty();
            r.source = r.ok ? "rete" : "non raggiungibile";
        }
        PPL_I("stremio", "richiesta %d: %s (%zu B, %s)", j->kind, r.ok ? "ok" : "ERRORE",
              r.body.size(), r.source.c_str());
        ::pthread_mutex_lock(&sx_mx_);
        sx_results_.push_back(std::move(r));
        ::pthread_mutex_unlock(&sx_mx_);
        delete j;
        return nullptr;
    }

    void sx_submit(int kind, int gen, int a, const std::string &url, int ttl)
    {
        auto *j = new SxJob{kind, gen, a, url,
                            ttl > 0 ? shop_cache_path(url, "stremio") : std::string(), ttl};
        if (!psplay::spawn_worker("stremio_job", &PsPlay::sx_worker, j))
        {
            delete j;
            stream_note_ = "Impossibile avviare la richiesta";
        }
    }

    std::string sx_dir() const
    {
        const std::string d = psplay::data_root() + "/stremio";
        ::mkdir(d.c_str(), 0755);
        return d;
    }

    static std::string sx_base(std::string url)
    {
        while (!url.empty() && (url.back() == ' ' || url.back() == '\r' || url.back() == '\n'))
            url.pop_back();
        if (url.rfind("stremio://", 0) == 0)
            url = "https://" + url.substr(10);
        const std::string m = "/manifest.json";
        if (url.size() > m.size() && url.compare(url.size() - m.size(), m.size(), m) == 0)
            url = url.substr(0, url.size() - m.size());
        while (!url.empty() && url.back() == '/')
            url.pop_back();
        return url;
    }

    void sx_save_addons()
    {
        if (FILE *f = std::fopen((sx_dir() + "/addons.txt").c_str(), "wb"))
        {
            std::fputs("# addon Stremio: un URL di manifest per riga\n", f);
            for (const SxAddon &a : sx_addons_)
                std::fprintf(f, "%s\n", a.url.c_str());
            std::fclose(f);
        }
        if (FILE *f = std::fopen((sx_dir() + "/active.txt").c_str(), "wb"))
        {
            if (sx_active_ >= 0 && sx_active_ < static_cast<int>(sx_addons_.size()))
                std::fprintf(f, "%s\n", sx_addons_[static_cast<std::size_t>(sx_active_)].url.c_str());
            std::fclose(f);
        }
    }

    void sx_load_subs()
    {
        if (FILE *f = std::fopen((sx_dir() + "/subs.cfg").c_str(), "rb"))
        {
            int a = subtitles_, b = sub_lang_, c = sub_size_, d = sub_translate_, e = sx_trans_lang_;
            if (std::fscanf(f, "%d %d %d %d %d", &a, &b, &c, &d, &e) == 5)
            {
                subtitles_ = std::clamp(a, 0, 1);
                sub_lang_ = std::clamp(b, 0, 4);
                sub_size_ = std::clamp(c, 0, 3);
                sub_translate_ = std::clamp(d, 0, 1);
                sx_trans_lang_ = std::clamp(e, 1, 16);
            }
            std::fclose(f);
        }
        ppcore::set_sub_trans_index(sub_translate_ ? sx_trans_lang_ : 0);
    }

    void sx_save_subs()
    {
        if (FILE *f = std::fopen((sx_dir() + "/subs.cfg").c_str(), "wb"))
        {
            std::fprintf(f, "%d %d %d %d %d\n", subtitles_, sub_lang_, sub_size_, sub_translate_,
                         sx_trans_lang_);
            std::fclose(f);
        }
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/subtitles.cfg"), "wb"))
        {
            std::fprintf(f, "%d %d %d %d\n", subtitles_, sub_lang_, sub_translate_, sub_size_);
            std::fclose(f);
        }
        ppcore::set_sub_trans_index(sub_translate_ ? sx_trans_lang_ : 0);
    }

    void sx_init()
    {
        sx_init_ = true;
        sx_addons_.clear();
        std::vector<std::string> urls;
        if (FILE *f = std::fopen((sx_dir() + "/addons.txt").c_str(), "rb"))
        {
            char line[1024];
            while (std::fgets(line, sizeof(line), f))
            {
                std::string u = line;
                while (!u.empty() && (u.back() == '\n' || u.back() == '\r' || u.back() == ' '))
                    u.pop_back();
                if (u.size() > 8 && u[0] != '#' &&
                    std::find(urls.begin(), urls.end(), u) == urls.end())
                    urls.push_back(u);
            }
            std::fclose(f);
        }
        if (urls.empty())
            urls = {"https://v3-cinemeta.strem.io/manifest.json",
                    "https://opensubtitles-v3.strem.io/manifest.json"};
        std::string active;
        if (FILE *f = std::fopen((sx_dir() + "/active.txt").c_str(), "rb"))
        {
            char line[1024] = {0};
            if (std::fgets(line, sizeof(line), f))
                active = line;
            std::fclose(f);
            while (!active.empty() && (active.back() == '\n' || active.back() == '\r'))
                active.pop_back();
        }
        sx_active_ = 0;
        for (std::size_t i = 0; i < urls.size(); ++i)
        {
            SxAddon a;
            a.url = urls[i];
            a.base = sx_base(urls[i]);
            const std::size_t h = a.base.find("//");
            a.name = h == std::string::npos ? a.base : a.base.substr(h + 2);
            if (urls[i] == active)
                sx_active_ = static_cast<int>(i);
            sx_addons_.push_back(std::move(a));
        }
        if (active.empty())
            for (std::size_t i = 0; i < sx_addons_.size(); ++i)
                if (sx_addons_[i].base.find("cinemeta") != std::string::npos)
                    sx_active_ = static_cast<int>(i);
        sx_save_addons();
        ++sx_gen_;
        for (std::size_t i = 0; i < sx_addons_.size(); ++i)
            sx_submit(kSxManifest, sx_gen_, static_cast<int>(i), sx_addons_[i].base + "/manifest.json",
                      24 * 3600);
        sx_load_subs();
        stream_note_ = "Carico gli addon...";
        sx_rebuild_addon_list();
        sx_rebuild_sub_list();
    }

    void sx_parse_manifest(SxAddon &ad, const std::string &body)
    {
        cJSON *root = cJSON_Parse(body.c_str());
        if (!root)
        {
            ad.state = -1;
            return;
        }
        const std::string nm = jstr(root, "name");
        if (!nm.empty())
            ad.name = nm;
        ad.cats.clear();
        ad.has_catalog = ad.has_stream = ad.has_subs = ad.has_meta = false;
        cJSON *res = cJSON_GetObjectItemCaseSensitive(root, "resources");
        for (int i = 0; cJSON_IsArray(res) && i < cJSON_GetArraySize(res); ++i)
        {
            cJSON *r = cJSON_GetArrayItem(res, i);
            const std::string n = cJSON_IsString(r) ? std::string(r->valuestring) : jstr(r, "name");
            ad.has_catalog |= n == "catalog";
            ad.has_stream |= n == "stream";
            ad.has_subs |= n == "subtitles";
            ad.has_meta |= n == "meta";
        }
        cJSON *cats = cJSON_GetObjectItemCaseSensitive(root, "catalogs");
        for (int i = 0; cJSON_IsArray(cats) && i < cJSON_GetArraySize(cats); ++i)
        {
            cJSON *c = cJSON_GetArrayItem(cats, i);
            bool required = false;
            cJSON *ex = cJSON_GetObjectItemCaseSensitive(c, "extra");
            for (int k = 0; cJSON_IsArray(ex) && k < cJSON_GetArraySize(ex); ++k)
                required |= cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(ex, k),
                                                                          "isRequired"));
            cJSON *er = cJSON_GetObjectItemCaseSensitive(c, "extraRequired");
            required |= cJSON_IsArray(er) && cJSON_GetArraySize(er) > 0;
            SxCat sc{jstr(c, "type"), jstr(c, "id"), jstr(c, "name")};
            if (!required && !sc.id.empty() && (sc.type == "movie" || sc.type == "series"))
                ad.cats.push_back(std::move(sc)); // i cataloghi che chiedono un genere/ricerca no
        }
        ad.has_catalog = !ad.cats.empty();
        ad.state = 1;
        cJSON_Delete(root);
    }

    const char *sx_type() const
    {
        return sx_tab_ == 1 ? "series" : "movie";
    }
    const SxAddon *sx_active_addon() const
    {
        return sx_active_ >= 0 && sx_active_ < static_cast<int>(sx_addons_.size())
                   ? &sx_addons_[static_cast<std::size_t>(sx_active_)]
                   : nullptr;
    }
    std::vector<const SxCat *> sx_cats() const
    {
        std::vector<const SxCat *> v;
        if (const SxAddon *a = sx_active_addon())
            for (const SxCat &c : a->cats)
                if (c.type == sx_type())
                    v.push_back(&c);
        return v;
    }

    // sceglie il catalogo `pos` (fra quelli del tipo della sezione) dell'addon attivo
    void stream_select(int pos)
    {
        if (!stream_items_.empty() && !stream_filtered_ && !sx_cur_key_.empty())
        {
            stream_mem_[sx_cur_key_] = stream_items_;
            stream_focus_mem_[sx_cur_key_] = stream_grid_.focus();
            stream_more_mem_[sx_cur_key_] = stream_more_;
        }
        stream_filtered_ = false;
        stream_detail_ = false;
        const SxAddon *ad = sx_active_addon();
        const auto cats = sx_cats();
        if (!ad || ad->state != 1 || cats.empty())
        {
            stream_items_.clear();
            stream_grid_gen_ = -1;
            sx_cur_key_ = ad && ad->state != 0 ? "vuoto" : ""; // niente richieste a ogni frame
            stream_note_ = !ad ? "Nessun addon: sezione Addon, Options per aggiungerne"
                           : ad->state == 0 ? "Carico l'addon " + ad->name + "..."
                           : ad->state < 0  ? ad->name + " non raggiungibile"
                                            : ad->name + " non ha cataloghi di questo tipo";
            return;
        }
        const int n = static_cast<int>(cats.size());
        pos = ((pos % n) + n) % n;
        sx_cat_[sx_tab_ == 1 ? 1 : 0] = pos;
        const SxCat &c = *cats[static_cast<std::size_t>(pos)];
        sx_cur_key_ = ad->base + "|" + c.type + "|" + c.id;
        const auto m = stream_mem_.find(sx_cur_key_);
        stream_focus_restore_ = stream_focus_mem_.count(sx_cur_key_) ? stream_focus_mem_[sx_cur_key_] : 0;
        if (m != stream_mem_.end())
        {
            ++stream_gen_;
            stream_busy_ = false;
            stream_items_ = m->second;
            stream_more_ = stream_more_mem_[sx_cur_key_];
            stream_grid_gen_ = -1;
            stream_note_ = ad->name + " \xC2\xB7 " + c.name + ": " + std::to_string(stream_items_.size()) + " titoli";
            return;
        }
        stream_items_.clear();
        stream_more_ = true;
        stream_grid_gen_ = -1;
        stream_request(0);
    }

    void stream_request(int skip)
    {
        const SxAddon *ad = sx_active_addon();
        const auto cats = sx_cats();
        if (!ad || cats.empty())
            return;
        const SxCat &c = *cats[static_cast<std::size_t>(sx_cat_[sx_tab_ == 1 ? 1 : 0] % static_cast<int>(cats.size()))];
        std::string url = ad->base + "/catalog/" + c.type + "/" + c.id;
        if (skip > 0)
            url += "/skip=" + std::to_string(skip);
        url += ".json";
        stream_busy_ = true;
        stream_note_ = skip > 0 ? "Carico altri titoli..." : "Carico " + c.name + "...";
        sx_submit(kSxCatalog, ++stream_gen_, skip, url, 6 * 3600);
    }

    void sx_rebuild_addon_list()
    {
        std::vector<ui::ListItem> v;
        for (std::size_t i = 0; i < sx_addons_.size(); ++i)
        {
            const SxAddon &a = sx_addons_[i];
            ui::ListItem it;
            it.title = a.name;
            it.subtitle = a.base;
            if (a.state == 0)
                it.value = "caricamento...";
            else if (a.state < 0)
                it.value = "non raggiungibile";
            else
            {
                std::string caps;
                auto add = [&](bool on, const char *w) {
                    if (on)
                        caps += std::string(caps.empty() ? "" : " \xC2\xB7 ") + w;
                };
                add(a.has_catalog, "Cataloghi");
                add(a.has_stream, "Fonti");
                add(a.has_subs, "Sottotitoli");
                it.value = caps.empty() ? "nessuna funzione nota" : caps;
            }
            if (static_cast<int>(i) == sx_active_)
                it.badge = "ATTIVO";
            it.tag = static_cast<int>(i);
            v.push_back(std::move(it));
        }
        const int f = sx_addon_list_.focus();
        sx_addon_list_.set_items(std::move(v));
        if (!sx_addons_.empty())
            sx_addon_list_.set_focus(std::clamp(f, 0, static_cast<int>(sx_addons_.size()) - 1), true);
    }

    void sx_rebuild_sub_list()
    {
        auto row = [](const char *t, std::string v, const char *sub, bool dis = false) {
            ui::ListItem it;
            it.title = t;
            it.value = std::move(v);
            it.subtitle = sub;
            it.disabled = dis;
            return it;
        };
        std::vector<ui::ListItem> v;
        v.push_back(row("Sottotitoli", subtitles_ ? "Accesi" : "Spenti", "Nei video e negli stream"));
        v.push_back(row("Lingua dei sottotitoli", kSxLangNames[std::clamp(sub_lang_, 0, 4)],
                        "Traccia interna e addon sottotitoli cercano prima questa"));
        v.push_back(row("Dimensione", kSxSizes[std::clamp(sub_size_, 0, 3)], "Anteprima a destra"));
        v.push_back(row("Traduzione automatica", sub_translate_ ? "Attiva" : "Spenta",
                        "Se manca la lingua scelta si prende l'inglese e lo si traduce"));
        v.push_back(row("Traduci in", kSxTransNames[std::clamp(sx_trans_lang_, 1, 16)],
                        "Lingua finale dei sottotitoli tradotti"));
        v.push_back(row("Lingua di partenza", "Rilevata automaticamente",
                        "Inglese o qualunque altra: la riconosce il motore", true));
        v.push_back(row("Motore di traduzione", "Google Translate (gtx)",
                        "Dal player ELF, senza chiave; traduzioni in cache", true));
        v.push_back(row("Svuota cache traduzioni", "", "Utile dopo aver cambiato lingua"));
        const int f = sx_sub_list_.focus();
        sx_sub_list_.set_items(std::move(v));
        sx_sub_list_.set_focus(std::clamp(f, 0, 7), true);
    }

    void sx_sub_change(int row, int dir, app::Feedback &feedback)
    {
        switch (row)
        {
        case 0:
            subtitles_ = !subtitles_;
            break;
        case 1:
            sub_lang_ = (sub_lang_ + dir + 5) % 5;
            break;
        case 2:
            sub_size_ = (sub_size_ + dir + 4) % 4;
            break;
        case 3:
            sub_translate_ = !sub_translate_;
            break;
        case 4:
            sx_trans_lang_ = (sx_trans_lang_ - 1 + dir + 16) % 16 + 1;
            break;
        case 7:
            pp_subtrans_reset();
            stream_note_ = "Cache traduzioni svuotata";
            break;
        default:
            feedback.play(audio::Cue::error, 0.6f, 0.0f, 0.7f);
            return;
        }
        sx_save_subs();
        sx_rebuild_sub_list();
        feedback.play(audio::Cue::toggle, 0.8f);
    }

    void sx_lists_setup()
    {
        sx_lists_init_ = true;
        for (ui::ListView *l : {&sx_addon_list_, &sx_sub_list_})
        {
            l->set_bounds({kMargin, 268, 1100, 730});
            l->style.row_height = 76.0f;
            l->style.title_size = 25.0f;
            l->style.subtitle_size = 17.0f;
            l->style.highlight.kind = ui::HighlightKind::bar;
        }
        dt_list_.set_bounds({741, 520, 891, 300});
        dt_list_.style.row_height = 60.0f;
        dt_list_.style.title_size = 21.0f;
        dt_list_.style.subtitle_size = 15.0f;
        dt_list_.style.highlight.kind = ui::HighlightKind::bar;
        sx_menu_.set_bounds({0, 0, 1920, 1080});
        sx_menu_.style.width = 520.0f;
        sx_prompt_.style.max_length = 400;
        sx_prompt_.style.done_label = "Aggiungi";
        sx_prompt_.style.cancel_label = "Annulla";
        sx_prompt_.style.auto_capital = false;
        sx_prompt_.style.empty_error = "Scrivi l'URL del manifest";
    }

    void stream_ui_tick()
    {
        if (!sx_lists_init_)
            sx_lists_setup();
        if (!stream_ui_init_)
        {
            stream_ui_init_ = true;
            grid_setup(stream_grid_, true);
            stream_grid_.art = [this](ui::Canvas &canvas, const gfx::Rect &art, float radius,
                                      const ui::CardItem &it, float focus) {
                if (it.tag < 0 || it.tag >= static_cast<int>(stream_items_.size()))
                    return;
                const StreamItem &si = stream_items_[static_cast<std::size_t>(it.tag)];
                draw_cover_fill(canvas, art, radius, si.poster, si.name, focus);
            };
        }
        grid_theme(stream_grid_);
        ui::Theme t = ui::default_theme();
        t.primary = t.accent = page_accent_;
        t.focus = page_accent_.with_alpha(0.6f);
        sx_addon_list_.style.theme = sx_sub_list_.style.theme = dt_list_.style.theme = t;
        sx_menu_.style.theme = t;
        sx_dialog_.style.theme = t;
        sx_prompt_.style.theme = t;
        const float dt = fm_dt_;
        sx_addon_list_.update(dt);
        sx_sub_list_.update(dt);
        dt_list_.update(dt);
        sx_menu_.update(dt);
        sx_dialog_.update(dt);
        sx_prompt_.update(dt);
        if (stream_grid_gen_ != 0)
        {
            const int keep = stream_grid_gen_ == -2 ? stream_grid_.focus()
                                                    : (stream_filtered_ ? 0 : stream_focus_restore_);
            stream_grid_gen_ = 0;
            std::vector<ui::CardItem> cards;
            cards.reserve(stream_items_.size());
            for (std::size_t i = 0; i < stream_items_.size(); ++i)
            {
                ui::CardItem c;
                c.title = stream_items_[i].name;
                c.subtitle = stream_items_[i].year;
                if (!stream_items_[i].rating.empty())
                    c.badge = stream_items_[i].rating;
                c.tag = static_cast<int>(i);
                cards.push_back(std::move(c));
            }
            stream_grid_.set_items(std::move(cards));
            if (!stream_items_.empty())
                stream_grid_.set_focus(std::clamp(keep, 0, static_cast<int>(stream_items_.size()) - 1), true);
        }
        stream_grid_.update(dt);
        if (sx_tab_ > 1)
            return;
        const int f = stream_grid_.focus(), n = static_cast<int>(stream_items_.size());
        for (int i = std::max(0, (f / 6 - 1) * 6); i < std::min(n, (f / 6 + 3) * 6); ++i)
            psplay::CoverCache::get().prefetch(stream_items_[static_cast<std::size_t>(i)].poster);
        if (!stream_busy_ && stream_more_ && !stream_filtered_ && n > 0 && f >= n - 12)
            stream_request(n);
        // l'addon attivo e' arrivato dopo l'ingresso nella pagina: si carica il catalogo
        if (!stream_busy_ && stream_items_.empty() && sx_cur_key_.empty())
        {
            const SxAddon *ad = sx_active_addon();
            if (ad && ad->state != 0)
                stream_select(sx_cat_[sx_tab_ == 1 ? 1 : 0]);
        }
    }

    // ---- scheda: fonti, stagioni ed episodi ----

    void sx_request_streams(const std::string &type, const std::string &id)
    {
        dt_streams_.clear();
        dt_pending_ = 0;
        dt_type_ = type;
        dt_video_id_ = id;
        for (std::size_t i = 0; i < sx_addons_.size(); ++i)
            if (sx_addons_[i].has_stream)
            {
                sx_submit(kSxStreams, dt_gen_, static_cast<int>(i),
                          sx_addons_[i].base + "/stream/" + type + "/" + id + ".json", 0);
                ++dt_pending_;
            }
        dt_note_ = dt_pending_ ? "Cerco le fonti..."
                               : "Nessun addon di fonti installato: sezione Addon, Options";
        dt_build_list();
    }

    void sx_open_detail(app::Feedback &feedback)
    {
        const int f = stream_grid_.focus();
        if (f < 0 || f >= static_cast<int>(stream_items_.size()))
            return;
        dt_item_ = stream_items_[static_cast<std::size_t>(f)];
        stream_detail_ = true;
        ++dt_gen_;
        dt_streams_.clear();
        dt_eps_.clear();
        dt_seasons_.clear();
        dt_season_ = 0;
        dt_note_.clear();
        if (dt_item_.type == "series")
        {
            dt_mode_ = 1;
            const SxAddon *src = nullptr;
            if (const SxAddon *a = sx_active_addon(); a && a->has_meta)
                src = a;
            for (const SxAddon &a : sx_addons_)
                if (!src && a.has_meta)
                    src = &a;
            if (src)
            {
                sx_submit(kSxMeta, dt_gen_, 0, src->base + "/meta/series/" + dt_item_.id + ".json",
                          6 * 3600);
                dt_note_ = "Carico stagioni ed episodi...";
            }
            else
                dt_note_ = "Nessun addon con i dettagli delle serie (Cinemeta)";
            dt_build_list();
        }
        else
        {
            dt_mode_ = 0;
            sx_request_streams("movie", dt_item_.id);
        }
        feedback.play(audio::Cue::modal_open, 0.9f);
    }

    std::vector<int> dt_season_eps() const
    {
        std::vector<int> v;
        if (dt_seasons_.empty())
            return v;
        const int season = dt_seasons_[static_cast<std::size_t>(std::clamp(dt_season_, 0, static_cast<int>(dt_seasons_.size()) - 1))];
        for (std::size_t i = 0; i < dt_eps_.size(); ++i)
            if (dt_eps_[i].season == season)
                v.push_back(static_cast<int>(i));
        return v;
    }

    void dt_build_list()
    {
        std::vector<ui::ListItem> v;
        if (dt_mode_ == 1)
            for (int idx : dt_season_eps())
            {
                const SxEpisode &e = dt_eps_[static_cast<std::size_t>(idx)];
                ui::ListItem it;
                char num[32];
                std::snprintf(num, sizeof(num), "%dx%02d", e.season, e.episode);
                it.title = std::string(num) + "  " + e.title;
                it.chevron = true;
                it.tag = idx;
                v.push_back(std::move(it));
            }
        else
            for (std::size_t i = 0; i < dt_streams_.size(); ++i)
            {
                const SxStream &st = dt_streams_[i];
                ui::ListItem it;
                it.title = st.label;
                it.subtitle = st.detail;
                if (st.url.empty())
                    it.badge = st.info_hash.empty() ? "LINK" : "TORRENT";
                it.tag = static_cast<int>(i);
                v.push_back(std::move(it));
            }
        dt_list_.set_items(std::move(v));
        dt_list_.set_focus(0, true);
    }

    void sx_apply_sub_prefs()
    {
        std::vector<std::string> langs;
        if (subtitles_)
        {
            const int l = std::clamp(sub_lang_, 0, 4);
            langs = {kSxLang3[l][0], kSxLang3[l][1]};
            if (l == 3)
                langs.push_back("fra");
            if (l == 4)
                langs.push_back("deu");
        }
        video_.set_sub_preference(langs, subtitles_ && sub_translate_);
        ppcore::set_sub_trans_index(sub_translate_ ? sx_trans_lang_ : 0);
    }

    void sx_play(const SxStream &st, app::Feedback &feedback)
    {
        if (st.url.empty())
        {
            dt_note_ = st.info_hash.empty()
                           ? "Link esterno: non riproducibile nel player"
                           : "Fonte torrent: lo streaming torrent non e' ancora nel player. "
                             "Con un addon debrid le fonti arrivano come link diretti.";
            feedback.play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
            return;
        }
        sx_apply_sub_prefs();
        PPL_I("stremio", "riproduco %s (%s)", dt_video_id_.c_str(), st.addon.c_str());
        if (!video_.open(st.url))
        {
            dt_note_ = "Non riproducibile: " + video_.error();
            feedback.play(audio::Cue::error, 0.8f, 0.0f, 0.7f);
            return;
        }
        if (context_.mixer && !context_.mixer->swap_stream(1, &video_.ring_))
            context_.mixer->attach_stream(1, &video_.ring_);
        media_name_ = dt_item_.name;
        if (dt_type_ == "series")
            for (const SxEpisode &e : dt_eps_)
                if (e.id == dt_video_id_)
                {
                    char se[32];
                    std::snprintf(se, sizeof(se), "  %dx%02d", e.season, e.episode);
                    media_name_ += se;
                }
        media_path_ = "stremio:" + dt_video_id_; // ripresa per titolo
        resume_checked_ = false;
        playing_ = true;
        play_time_ = 0.0f;
        sx_return_ = true;
        sx_return_page_ = page_;
        page_ = Page::video;
        apply_palette(false);
        feedback.play(audio::Cue::open, 0.9f);
        // sottotitoli dagli addon (OpenSubtitles v3...)
        ++play_gen_;
        sx_sub_requested_ = false;
        if (subtitles_)
            for (std::size_t i = 0; i < sx_addons_.size(); ++i)
                if (sx_addons_[i].has_subs)
                    sx_submit(kSxSubList, play_gen_, static_cast<int>(i),
                              sx_addons_[i].base + "/subtitles/" + dt_type_ + "/" + dt_video_id_ + ".json",
                              6 * 3600);
    }

    // risultati dei thread di rete, applicati sul thread UI
    void stream_poll()
    {
        std::vector<SxResult> rs;
        ::pthread_mutex_lock(&sx_mx_);
        rs.swap(sx_results_);
        ::pthread_mutex_unlock(&sx_mx_);
        for (SxResult &r : rs)
        {
            if (r.kind == kSxManifest)
            {
                if (r.gen != sx_gen_ || r.a < 0 || r.a >= static_cast<int>(sx_addons_.size()))
                    continue;
                SxAddon &ad = sx_addons_[static_cast<std::size_t>(r.a)];
                if (r.ok)
                    sx_parse_manifest(ad, r.body);
                else
                    ad.state = -1;
                sx_rebuild_addon_list();
                if (r.a == sx_active_ && sx_tab_ < 2)
                    stream_select(sx_cat_[sx_tab_ == 1 ? 1 : 0]);
            }
            else if (r.kind == kSxCatalog)
            {
                if (r.gen != stream_gen_)
                    continue;
                std::vector<StreamItem> got;
                if (r.ok)
                    stream_parse(r.body, got);
                if (r.a == 0)
                    stream_items_.clear();
                std::set<std::string> have;
                for (const StreamItem &it : stream_items_)
                    have.insert(it.id);
                std::size_t added = 0;
                for (StreamItem &it : got)
                    if (have.insert(it.id).second)
                    {
                        stream_items_.push_back(std::move(it));
                        ++added;
                    }
                stream_more_ = r.ok && added > 0;
                stream_busy_ = false;
                stream_mem_[sx_cur_key_] = stream_items_;
                stream_more_mem_[sx_cur_key_] = stream_more_;
                const SxAddon *ad = sx_active_addon();
                stream_note_ = (ad ? ad->name : std::string("Stremio")) + ": " +
                               std::to_string(stream_items_.size()) + " titoli (" + r.source + ")";
                stream_grid_gen_ = r.a == 0 ? -1 : (added > 0 ? -2 : 0);
            }
            else if (r.kind == kSxMeta)
            {
                if (r.gen != dt_gen_ || !stream_detail_)
                    continue;
                dt_eps_.clear();
                dt_seasons_.clear();
                cJSON *root = r.ok ? cJSON_Parse(r.body.c_str()) : nullptr;
                cJSON *meta = root ? cJSON_GetObjectItemCaseSensitive(root, "meta") : nullptr;
                cJSON *vids = meta ? cJSON_GetObjectItemCaseSensitive(meta, "videos") : nullptr;
                for (int i = 0; cJSON_IsArray(vids) && i < cJSON_GetArraySize(vids); ++i)
                {
                    cJSON *v = cJSON_GetArrayItem(vids, i);
                    SxEpisode e;
                    e.season = jint(v, "season");
                    e.episode = jint(v, "episode");
                    e.id = jstr(v, "id");
                    e.title = jstr(v, "name");
                    if (e.title.empty())
                        e.title = jstr(v, "title");
                    if (!e.id.empty())
                        dt_eps_.push_back(std::move(e));
                }
                cJSON_Delete(root);
                std::sort(dt_eps_.begin(), dt_eps_.end(), [](const SxEpisode &a, const SxEpisode &b) {
                    return a.season != b.season ? a.season < b.season : a.episode < b.episode;
                });
                for (const SxEpisode &e : dt_eps_)
                    if (dt_seasons_.empty() || dt_seasons_.back() != e.season)
                        dt_seasons_.push_back(e.season);
                dt_season_ = 0;
                for (std::size_t i = 0; i < dt_seasons_.size(); ++i)
                    if (dt_seasons_[i] > 0)
                    {
                        dt_season_ = static_cast<int>(i); // gli "speciali" (stagione 0) dopo
                        break;
                    }
                dt_note_ = dt_eps_.empty() ? "Nessun episodio nei metadati" : "";
                if (dt_mode_ == 1)
                    dt_build_list();
            }
            else if (r.kind == kSxStreams)
            {
                if (r.gen != dt_gen_ || !stream_detail_)
                    continue;
                --dt_pending_;
                const std::string addon = r.a >= 0 && r.a < static_cast<int>(sx_addons_.size())
                                              ? sx_addons_[static_cast<std::size_t>(r.a)].name
                                              : "addon";
                cJSON *root = r.ok ? cJSON_Parse(r.body.c_str()) : nullptr;
                cJSON *arr = root ? cJSON_GetObjectItemCaseSensitive(root, "streams") : nullptr;
                for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && dt_streams_.size() < 200; ++i)
                {
                    cJSON *x = cJSON_GetArrayItem(arr, i);
                    SxStream st;
                    st.addon = addon;
                    st.url = jstr(x, "url");
                    st.info_hash = jstr(x, "infoHash");
                    const std::string nm = first_line(jstr(x, "name"));
                    std::string ti = jstr(x, "title");
                    if (ti.empty())
                        ti = jstr(x, "description");
                    st.label = addon + (nm.empty() ? "" : " \xC2\xB7 " + nm);
                    for (char &c : ti)
                        if (c == '\n')
                            c = ' ';
                    st.detail = ti.substr(0, 160);
                    dt_streams_.push_back(std::move(st));
                }
                cJSON_Delete(root);
                // prima le fonti riproducibili (link diretti)
                std::stable_sort(dt_streams_.begin(), dt_streams_.end(), [](const SxStream &a, const SxStream &b) {
                    return !a.url.empty() && b.url.empty();
                });
                std::size_t direct = 0;
                for (const SxStream &st : dt_streams_)
                    direct += st.url.empty() ? 0 : 1;
                dt_note_ = dt_pending_ > 0 ? "Cerco le fonti..."
                           : dt_streams_.empty() ? "Nessuna fonte trovata dagli addon installati"
                           : std::to_string(dt_streams_.size()) + " fonti, " + std::to_string(direct) +
                                 " riproducibili";
                if (dt_mode_ != 1)
                    dt_build_list();
            }
            else if (r.kind == kSxSubList)
            {
                if (r.gen != play_gen_ || sx_sub_requested_ || !r.ok)
                    continue;
                cJSON *root = cJSON_Parse(r.body.c_str());
                cJSON *arr = root ? cJSON_GetObjectItemCaseSensitive(root, "subtitles") : nullptr;
                std::string pick_url, pick_lang;
                const int l = std::clamp(sub_lang_, 0, 4);
                auto pick = [&](const char *want3, const char *want2) {
                    for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr) && pick_url.empty(); ++i)
                    {
                        cJSON *x = cJSON_GetArrayItem(arr, i);
                        const std::string lg = jstr(x, "lang");
                        if (lg == want3 || lg == want2)
                        {
                            pick_url = jstr(x, "url");
                            pick_lang = lg;
                        }
                    }
                };
                pick(kSxLang3[l][0], kSxLang3[l][1]);
                if (pick_url.empty() && l == 3)
                    pick("fra", "fr");
                if (pick_url.empty() && l == 4)
                    pick("deu", "de");
                if (pick_url.empty() && sub_translate_)
                    pick("eng", "en"); // da tradurre
                cJSON_Delete(root);
                if (!pick_url.empty())
                {
                    sx_sub_requested_ = true;
                    sx_sub_label_ = (r.a >= 0 && r.a < static_cast<int>(sx_addons_.size())
                                         ? sx_addons_[static_cast<std::size_t>(r.a)].name
                                         : std::string("addon")) +
                                    " (" + pick_lang + ")";
                    sx_submit(kSxSubFile, play_gen_, r.a, pick_url, 24 * 3600);
                }
            }
            else if (r.kind == kSxSubFile)
            {
                if (r.gen != play_gen_ || !r.ok)
                    continue;
                std::vector<psplay::SubCue> cues = psplay::srt_parse(r.body);
                if (!cues.empty() && video_.active())
                    video_.load_external_subtitles(std::move(cues), sx_sub_label_);
            }
        }
    }

    void sx_add_addon(std::string url)
    {
        if (url.find("://") == std::string::npos)
            url = "https://" + url;
        const std::string base = sx_base(url);
        for (const SxAddon &a : sx_addons_)
            if (a.base == base)
            {
                stream_note_ = "Addon gia' installato";
                return;
            }
        SxAddon a;
        a.url = base + "/manifest.json";
        a.base = base;
        const std::size_t h = base.find("//");
        a.name = h == std::string::npos ? base : base.substr(h + 2);
        sx_addons_.push_back(std::move(a));
        sx_save_addons();
        sx_submit(kSxManifest, sx_gen_, static_cast<int>(sx_addons_.size()) - 1, base + "/manifest.json",
                  24 * 3600);
        sx_rebuild_addon_list();
        stream_note_ = "Addon aggiunto, carico il manifest...";
    }

    void sx_remove_addon(int idx)
    {
        if (idx < 0 || idx >= static_cast<int>(sx_addons_.size()))
            return;
        stream_note_ = "Rimosso " + sx_addons_[static_cast<std::size_t>(idx)].name;
        const bool was_active = idx == sx_active_;
        sx_addons_.erase(sx_addons_.begin() + idx);
        if (sx_active_ > idx || sx_active_ >= static_cast<int>(sx_addons_.size()))
            sx_active_ = std::max(0, sx_active_ - 1);
        ++sx_gen_; // gli indici sono cambiati: i manifest ancora in viaggio si richiedono
        for (std::size_t i = 0; i < sx_addons_.size(); ++i)
            if (sx_addons_[i].state == 0)
                sx_submit(kSxManifest, sx_gen_, static_cast<int>(i), sx_addons_[i].base + "/manifest.json",
                          24 * 3600);
        sx_save_addons();
        sx_rebuild_addon_list();
        if (was_active)
        {
            stream_items_.clear();
            sx_cur_key_.clear();
            stream_grid_gen_ = -1;
        }
    }

    void sx_open_add_menu(app::Feedback &feedback)
    {
        static const char *kKnown[][2] = {
            {"Cinemeta (cataloghi film e serie)", "https://v3-cinemeta.strem.io/manifest.json"},
            {"OpenSubtitles v3 (sottotitoli)", "https://opensubtitles-v3.strem.io/manifest.json"},
            {"Torrentio (fonti torrent)", "https://torrentio.strem.fun/manifest.json"},
        };
        std::vector<ui::MenuItem> m;
        for (int k = 0; k < 3; ++k)
        {
            ui::MenuItem it;
            it.label = kKnown[k][0];
            it.tag = 100 + k;
            for (const SxAddon &a : sx_addons_)
                if (a.base == sx_base(kKnown[k][1]))
                    it.disabled = true;
            if (it.disabled)
                it.shortcut = "installato";
            m.push_back(std::move(it));
        }
        ui::MenuItem sep;
        sep.separator = true;
        m.push_back(sep);
        ui::MenuItem manual;
        manual.label = "Inserisci l'URL di un manifest...";
        manual.tag = 200;
        m.push_back(manual);
        sx_menu_.set_items(std::move(m));
        sx_menu_.open(sx_addon_list_.row_rect(std::max(0, sx_addon_list_.focus())), feedback);
    }

    void update_streaming(const InputFrame &input, app::Feedback &feedback)
    {
        if (!sx_init_)
            sx_init();
        stream_ui_tick();
        // finestre modali della sezione Addon
        if (sx_prompt_.is_open())
        {
            if (sx_prompt_.handle(input, feedback) == ui::Event::activated)
                sx_add_addon(sx_prompt_.text());
            page_ate_back_ = true;
            return;
        }
        if (sx_dialog_.is_open())
        {
            if (sx_dialog_.handle(input, feedback) == ui::Event::activated && sx_dialog_.choice() == 1)
                sx_remove_addon(sx_remove_idx_);
            page_ate_back_ = true;
            return;
        }
        if (sx_menu_.is_open())
        {
            if (sx_menu_.handle(input, feedback) == ui::Event::activated)
            {
                const int f = sx_menu_.focus();
                const int tag = f >= 0 && f < static_cast<int>(sx_menu_.items().size())
                                    ? sx_menu_.items()[static_cast<std::size_t>(f)].tag
                                    : 0;
                static const char *kKnownUrl[] = {"https://v3-cinemeta.strem.io/manifest.json",
                                                  "https://opensubtitles-v3.strem.io/manifest.json",
                                                  "https://torrentio.strem.fun/manifest.json"};
                if (tag >= 100 && tag < 103)
                    sx_add_addon(kKnownUrl[tag - 100]);
                else if (tag == 200)
                {
                    sx_prompt_.set_title("URL del manifest dell'addon");
                    sx_prompt_.open(feedback, "https://");
                }
            }
            page_ate_back_ = true;
            return;
        }
        if (stream_detail_)
        {
            if (input.is_pressed(Action::back))
            {
                if (dt_mode_ == 2)
                {
                    dt_mode_ = 1;
                    ++dt_gen_; // le fonti dell'episodio ancora in arrivo non servono piu'
                    dt_note_.clear();
                    dt_build_list();
                }
                else
                    stream_detail_ = false;
                page_ate_back_ = true;
                feedback.play(audio::Cue::modal_close, 0.8f);
                return;
            }
            if (dt_mode_ == 1 && (input.nav == Direction::left || input.nav == Direction::right) &&
                dt_seasons_.size() > 1)
            {
                const int n = static_cast<int>(dt_seasons_.size());
                dt_season_ = (dt_season_ + (input.nav == Direction::right ? 1 : -1) + n) % n;
                dt_build_list();
                feedback.play(audio::Cue::tab, 0.8f);
                return;
            }
            if (dt_list_.handle(input, feedback) == ui::Event::activated)
            {
                const int f = dt_list_.focus();
                const auto &items = dt_list_.items();
                if (f >= 0 && f < static_cast<int>(items.size()))
                {
                    const int tag = items[static_cast<std::size_t>(f)].tag;
                    if (dt_mode_ == 1 && tag >= 0 && tag < static_cast<int>(dt_eps_.size()))
                    {
                        dt_mode_ = 2;
                        ++dt_gen_;
                        sx_request_streams("series", dt_eps_[static_cast<std::size_t>(tag)].id);
                    }
                    else if (dt_mode_ != 1 && tag >= 0 && tag < static_cast<int>(dt_streams_.size()))
                        sx_play(dt_streams_[static_cast<std::size_t>(tag)], feedback);
                }
            }
            return;
        }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            const int was = sx_tab_;
            sx_tab_ = (sx_tab_ + (input.is_pressed(Action::page_next) ? 1 : 3)) % 4;
            if (sx_tab_ < 2 && (was != sx_tab_))
                stream_select(sx_cat_[sx_tab_ == 1 ? 1 : 0]);
            feedback.play(audio::Cue::tab, 0.9f);
            return;
        }
        if (sx_tab_ < 2)
        {
            if (input.is_pressed(Action::north) && sx_cats().size() > 1)
            {
                stream_select(sx_cat_[sx_tab_ == 1 ? 1 : 0] + 1);
                feedback.play(audio::Cue::tab, 0.8f);
                return;
            }
            if (!stream_items_.empty() && !input.is_pressed(Action::back) &&
                stream_grid_.handle(input, feedback) == ui::Event::activated)
            {
                sx_open_detail(feedback);
                return;
            }
            if (input.is_pressed(Action::back) && stream_filtered_)
            {
                const auto m = stream_mem_.find(sx_cur_key_);
                if (m != stream_mem_.end())
                    stream_items_ = m->second;
                stream_filtered_ = false;
                stream_grid_gen_ = -1;
                page_ate_back_ = true;
                feedback.play(audio::Cue::back, 0.8f);
            }
            if (input.is_pressed(Action::west))
                kbd_open(4, feedback);
            return;
        }
        if (sx_tab_ == 2)
        {
            const ui::Event ev = input.is_pressed(Action::back) ? ui::Event::none
                                                                : sx_addon_list_.handle(input, feedback);
            const int f = sx_addon_list_.focus();
            if (ev == ui::Event::activated && f >= 0 && f < static_cast<int>(sx_addons_.size()))
            {
                if (sx_addons_[static_cast<std::size_t>(f)].has_catalog)
                {
                    sx_active_ = f;
                    sx_save_addons();
                    sx_rebuild_addon_list();
                    stream_items_.clear();
                    sx_cur_key_.clear();
                    sx_cat_[0] = sx_cat_[1] = 0;
                    stream_grid_gen_ = -1;
                    stream_note_ = sx_addons_[static_cast<std::size_t>(f)].name + " e' ora la fonte dei cataloghi";
                    feedback.play(audio::Cue::toggle, 0.9f);
                }
                else
                {
                    stream_note_ = "Questo addon non ha cataloghi";
                    feedback.play(audio::Cue::error, 0.7f, 0.0f, 0.7f);
                }
            }
            if (input.is_pressed(Action::north) && f >= 0 && f < static_cast<int>(sx_addons_.size()))
            {
                sx_remove_idx_ = f;
                ui::DialogContent c;
                c.icon = ui::StatusKind::danger;
                c.title = "Rimuovere " + sx_addons_[static_cast<std::size_t>(f)].name + "?";
                c.body = "Potrai aggiungerlo di nuovo da Options.";
                c.buttons = {{"Annulla"}, {"Rimuovi", ui::ButtonKind::primary, true}};
                sx_dialog_.open(std::move(c), feedback);
            }
            if (input.is_pressed(Action::menu))
                sx_open_add_menu(feedback);
            return;
        }
        // sezione Sottotitoli
        const int row = sx_sub_list_.focus();
        if (input.nav == Direction::left || input.nav == Direction::right)
        {
            sx_sub_change(row, input.nav == Direction::right ? 1 : -1, feedback);
            return;
        }
        if (!input.is_pressed(Action::back) && sx_sub_list_.handle(input, feedback) == ui::Event::activated)
            sx_sub_change(row, 1, feedback);
    }

    void stremio_hints(std::vector<ui::Hint> &h, std::string &status, Color &status_col) const
    {
        using B = ui::Button;
        auto add = [&](B b, const char *label, B second = B::none) {
            h.push_back(ui::Hint{b, label, second});
        };
        if (sx_menu_.is_open() || sx_dialog_.is_open() || sx_prompt_.is_open())
        {
            add(B::dpad, "Scegli");
            add(B::cross, "Conferma");
            add(B::circle, "Annulla");
            return;
        }
        if (stream_detail_)
        {
            if (dt_mode_ == 1)
            {
                add(B::dpad, "Episodio e stagione");
                add(B::cross, "Fonti");
                add(B::circle, "Chiudi");
            }
            else
            {
                add(B::dpad, "Fonte");
                add(B::cross, "Riproduci");
                add(B::circle, dt_mode_ == 2 ? "Episodi" : "Chiudi");
            }
            status = dt_note_;
            return;
        }
        add(B::l1, "Sezione", B::r1);
        if (sx_tab_ < 2)
        {
            add(B::dpad, "Sfoglia");
            add(B::cross, "Scheda");
            add(B::triangle, "Catalogo");
            add(B::square, "Cerca");
            add(B::circle, stream_filtered_ ? "Tutti i titoli" : "Indietro");
        }
        else if (sx_tab_ == 2)
        {
            add(B::cross, "Usa per i cataloghi");
            add(B::triangle, "Rimuovi");
            add(B::options, "Aggiungi");
            add(B::circle, "Indietro");
        }
        else
        {
            add(B::dpad, "Scegli e cambia");
            add(B::cross, "Cambia");
            add(B::circle, "Indietro");
        }
        status = stream_note_;
        if (stream_busy_)
            status_col = Color::rgb(0xf5b041);
    }

    void draw_streaming(gfx::DrawList &list) const
    {
        const ui::Fonts &fonts = context_.fonts;
        ui::Canvas canvas{list, fonts, 0, clock_};
        if (sx_tab_ < 2)
        {
            if (!stream_items_.empty())
                stream_grid_.draw(canvas);
            else if (stream_busy_ || sx_cur_key_.empty())
                draw_grid_skeleton(list);
            else
                ui::paragraph(list, fonts.regular, stream_note_.c_str(), kMargin, 360, 26, 1200, 38,
                              kWhite.with_alpha(0.55f), 3);
        }
        else if (sx_tab_ == 2)
        {
            sx_addon_list_.draw(canvas);
            ui::paragraph(list, fonts.regular,
                          "Gli addon danno a Stremio cataloghi, fonti e sottotitoli. "
                          "L'addon ATTIVO fornisce le griglie Film e Serie; le fonti e i "
                          "sottotitoli si cercano in tutti quelli che li offrono.",
                          1200, 300, 22, 670, 34, kWhite.with_alpha(0.6f), 8);
        }
        else
        {
            sx_sub_list_.draw(canvas);
            // anteprima della dimensione scelta
            static const float kSz[4] = {24.0f, 32.0f, 42.0f, 54.0f};
            const float fs = kSz[std::clamp(sub_size_, 0, 3)];
            const Rect pv{1200, 300, 670, 380};
            list.rounded_rect(pv, 22, Color::rgb(0x0b1020, 0.9f));
            list.gradient_rect({pv.x, pv.y, pv.w, pv.h * 0.6f}, 22, page_accent_.with_alpha(0.25f),
                               Color::rgb(0x0b1020, 0.0f));
            const char *sample = sub_translate_ ? "Testo tradotto automaticamente" : "Ciao, come stai?";
            const float w = std::min(pv.w - 30, fonts.semibold.measure(sample, fs) + 36);
            list.rounded_rect({pv.cx() - w * 0.5f, pv.y + pv.h - fs - 60, w, fs + 14}, 10,
                              Color::rgb(0x000000, 0.62f));
            ui::text(list, fonts.semibold, sample, pv.cx(), pv.y + pv.h - 60 + 4 - fs * 0.18f, fs, kWhite,
                     gfx::Align::center);
            ui::text(list, fonts.regular, "ANTEPRIMA", pv.x + 24, pv.y + 40, 16, kWhite.with_alpha(0.5f),
                     gfx::Align::left, 2.0f);
        }
        draw_header_band(list);
        page_header(list, "Media", "Stremio");
        static const std::vector<std::string> kTabs = {"Film", "Serie", "Addon", "Sottotitoli"};
        draw_switcher(list, kTabs, sx_tab_, 128.0f);
        if (sx_tab_ < 2)
        {
            std::string line;
            const SxAddon *ad = sx_active_addon();
            const auto cats = sx_cats();
            if (ad && !cats.empty())
            {
                const SxCat &c = *cats[static_cast<std::size_t>(sx_cat_[sx_tab_ == 1 ? 1 : 0] % static_cast<int>(cats.size()))];
                line = ad->name + "  \xC2\xB7  " + c.name;
                if (!stream_items_.empty())
                    line += "  \xC2\xB7  " + std::to_string(stream_grid_.focus() + 1) + " / " +
                            std::to_string(stream_items_.size()) + (stream_more_ && !stream_filtered_ ? "+" : "");
                if (cats.size() > 1)
                    line += "  \xC2\xB7  Triangolo: altro catalogo";
            }
            ui::text(list, fonts.regular, line.c_str(), 48, 232, 18, kWhite.with_alpha(0.5f));
        }
    }

    void draw_stream_overlay(app::Frame &frame) const
    {
        if (page_ != Page::streaming && page_ != Page::stremio)
            return;
        const ui::Fonts &fonts = context_.fonts;
        if (!stream_detail_)
        {
            if (sx_menu_.is_open() || sx_dialog_.visible() || sx_prompt_.visible())
            {
                if (sx_dialog_.visible() || sx_prompt_.visible())
                    frame.glass = true;
                ui::Canvas overlay{frame.overlay, fonts, frame.glass_texture, clock_};
                sx_menu_.draw(overlay);
                sx_dialog_.draw(overlay);
                sx_prompt_.draw(overlay);
            }
            return;
        }
        const StreamItem &it = dt_item_;
        gfx::DrawList &list = frame.overlay;
        frame.glass = true;
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x03050b, 0.6f));
        const Rect panel{240, 170, 1440, 700};
        if (frame.glass_texture)
            list.glass(frame.glass_texture, panel, 30, Color::rgb(0x0d1220, 0.82f));
        else
            list.rounded_rect(panel, 30, Color::rgb(0x0d1220, 0.97f));
        list.bordered_rect(panel, 30, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.12f));
        ui::Canvas canvas{list, fonts, frame.glass_texture, clock_};
        const Rect poster{panel.x + 40, panel.y + 40, 413, 620};
        list.shadow({poster.x, poster.y + 10, poster.w, poster.h}, 18, 30, Color::rgb(0x000000, 0.5f));
        draw_cover_fill(canvas, poster, 18, it.poster, it.name, 1.0f);
        const float tx = poster.x + poster.w + 48, tw = panel.x + panel.w - 48 - tx;
        ui::paragraph(list, fonts.display, it.name.c_str(), tx, panel.y + 86, 40, tw, 48, kWhite, 1);
        std::string meta = it.type == "series" ? "Serie" : "Film";
        if (!it.year.empty())
            meta += "  \xC2\xB7  " + it.year;
        if (!it.rating.empty())
            meta += "  \xC2\xB7  IMDb " + it.rating;
        if (!it.genres.empty())
            meta += "  \xC2\xB7  " + it.genres;
        ui::text(list, fonts.semibold, meta.c_str(), tx, panel.y + 132, 20, page_accent_);
        ui::paragraph(list, fonts.regular, it.desc.empty() ? "Nessuna trama nei metadati." : it.desc.c_str(),
                      tx, panel.y + 172, 21, tw, 30, kWhite.with_alpha(0.8f), 5);
        std::string head;
        if (dt_mode_ == 1)
        {
            if (!dt_seasons_.empty())
            {
                const int season = dt_seasons_[static_cast<std::size_t>(std::clamp(dt_season_, 0, static_cast<int>(dt_seasons_.size()) - 1))];
                head = (season == 0 ? std::string("Speciali") : "Stagione " + std::to_string(season)) + "  (" +
                       std::to_string(dt_season_eps().size()) + " episodi)";
                if (dt_seasons_.size() > 1)
                    head += "   \xC2\xB7  sinistra/destra: altra stagione";
            }
            else
                head = "Episodi";
        }
        else
            head = "Fonti" + (dt_streams_.empty() ? std::string() : "  (" + std::to_string(dt_streams_.size()) + ")");
        ui::text(list, fonts.semibold, head.c_str(), tx, panel.y + 336, 20, kWhite.with_alpha(0.85f));
        dt_list_.draw(canvas);
        if (!dt_note_.empty())
            ui::paragraph(list, fonts.regular, dt_note_.c_str(), tx, panel.y + panel.h - 30, 18, tw, 24,
                          kWhite.with_alpha(0.6f), 1);
    }

''')

# ------------------------------------------------------------------ membri v7.10 -> v7.11
cut('''    // v7.10: streaming
    ui::GridView stream_grid_;''', '''    static inline bool stream_res_ok_ = false;''', '''    // v7.11: Stremio / Streaming
    ui::GridView stream_grid_;
    bool stream_ui_init_ = false, stream_busy_ = false, stream_more_ = true;
    bool stream_filtered_ = false, stream_detail_ = false;
    int stream_grid_gen_ = -1, stream_focus_restore_ = 0, stream_gen_ = 0;
    std::vector<StreamItem> stream_items_;
    std::map<std::string, std::vector<StreamItem>> stream_mem_;
    std::map<std::string, int> stream_focus_mem_;
    std::map<std::string, bool> stream_more_mem_;
    std::string stream_note_, sx_cur_key_;
    bool sx_init_ = false, sx_return_ = false, sx_lists_init_ = false, sx_sub_requested_ = false;
    Page sx_return_page_ = Page::stremio;
    int sx_tab_ = 0, sx_active_ = 0, sx_gen_ = 0, sx_trans_lang_ = 1, sx_remove_idx_ = -1;
    int sx_cat_[2] = {0, 0};
    float sx_trans_tick_ = 0.0f;
    std::vector<SxAddon> sx_addons_;
    ui::ListView sx_addon_list_, sx_sub_list_, dt_list_;
    ui::Menu sx_menu_;
    ui::Dialog sx_dialog_;
    ui::InputPrompt sx_prompt_;
    StreamItem dt_item_;
    int dt_mode_ = 0, dt_gen_ = 0, dt_pending_ = 0, dt_season_ = 0, play_gen_ = 0;
    std::vector<SxStream> dt_streams_;
    std::vector<SxEpisode> dt_eps_;
    std::vector<int> dt_seasons_;
    std::string dt_note_, dt_video_id_, dt_type_, sx_sub_label_;
    static inline pthread_mutex_t sx_mx_ = PTHREAD_MUTEX_INITIALIZER;
    static inline std::vector<SxResult> sx_results_;''')
# l'ultima riga del vecchio blocco (marcatore di fine) va tolta
rep('''sx_results_;    static inline bool stream_res_ok_ = false;''', '''sx_results_;''')

io.open(P, 'w', encoding='utf-8').write(s)

# versione
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V, encoding='utf-8').read()
assert v.count('"contentVersion": "01.007.010"') == 1
io.open(V, 'w', encoding='utf-8').write(v.replace('"contentVersion": "01.007.010"', '"contentVersion": "01.007.011"'))
s2 = io.open(P, encoding='utf-8').read()
assert s2.count('psplay::log::init("PS Play Native GL v7.10");') == 1
io.open(P, 'w', encoding='utf-8').write(s2.replace('psplay::log::init("PS Play Native GL v7.10");',
                                                   'psplay::log::init("PS Play Native GL v7.11");'))
print('patch_v711_a: ok')
