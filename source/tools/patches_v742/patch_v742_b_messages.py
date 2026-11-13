# v7.42: avvisi in-app (stesso formato di messages.json di BlackBox)
#  - all'avvio scarica gli avvisi dall'indirizzo in /data/ps_play/messages_url.txt (es. un file
#    su GitHub), oppure legge /data/ps_play/messages.json (prove locali); 3 tentativi
#  - formato: {"messages":[{"id":"...","ts":<unix>,"texts":{"en":"...","it":"...",...}}]}
#  - ogni avviso nuovo compare una sola volta sulla home, nella lingua dell'app (poi inglese,
#    poi il primo disponibile); Croce lo chiude e lo segna come letto (messages_seen.txt)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

s = load('src/concepts/psplay.cpp')
# avvio del caricamento
s = rep(s, '''        ec_load(); // v7.41''', '''        ec_load(); // v7.41
        psplay::spawn_worker("messages", &PsPlay::msg_worker, this); // v7.42''')
# input sulla home: chiusura dell'avviso
s = rep(s, '''    void update_home(const InputFrame &input, app::Feedback &feedback)
    {''', '''    void update_home(const InputFrame &input, app::Feedback &feedback)
    {
        if (msg_show_) // v7.42: avviso in primo piano
        {
            if (input.is_pressed(Action::confirm) || input.is_pressed(Action::back))
            {
                msg_seen_add(msg_cur_.id);
                msg_show_ = false;
                page_ate_back_ = input.is_pressed(Action::back);
                feedback.play(audio::Cue::modal_close, 0.8f);
            }
            return;
        }
        msg_pick(); // v7.42: avviso nuovo da mostrare?''')
s = rep(s, '''            draw_notifications(frame.overlay);''', '''            draw_notifications(frame.overlay);
        draw_message(frame.overlay); // v7.42''')
# funzioni
s = rep(s, '''    // v7.42: immagini dei giochi PS5 (Title ID -> titolo, copertina, panoramica)''', '''    // ---------------- v7.42: avvisi in-app ----------------
    struct AppMsg
    {
        std::string id, text;
        long long ts = 0;
    };
    static void *msg_worker(void *arg)
    {
        PsPlay *self = static_cast<PsPlay *>(arg);
        std::string url, body;
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/messages_url.txt"), "rb"))
        {
            char line[1024] = {0};
            if (std::fgets(line, sizeof(line), f))
                url = line;
            std::fclose(f);
            while (!url.empty() && (url.back() == '\\n' || url.back() == '\\r' || url.back() == ' '))
                url.pop_back();
        }
        if (!url.empty())
            for (int tryn = 0; tryn < 3 && body.empty(); ++tryn)
            {
                if (tryn)
                    ::sleep(10); // la rete puo' non essere pronta subito dopo l'avvio
                std::string b;
                if (psplay::http_get(url, b, 1 << 20) == 200)
                    body = b;
            }
        if (body.empty())
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/messages.json"), "rb"))
            {
                char buf[8192];
                std::size_t n;
                while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
                    body.append(buf, n);
                std::fclose(f);
            }
        std::vector<std::pair<std::string, AppMsg>> raw; // lingua -> testo scelto dopo
        std::vector<AppMsg> out;
        static const char *const kLang[] = {"en", "it", "es", "fr", "de"};
        const char *want = kLang[std::clamp(self->lang_, 0, 4)];
        if (cJSON *root = cJSON_Parse(body.c_str()))
        {
            const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "messages");
            for (int i = 0; cJSON_IsArray(arr) && i < cJSON_GetArraySize(arr); ++i)
            {
                const cJSON *m = cJSON_GetArrayItem(arr, i);
                AppMsg a;
                const cJSON *id = cJSON_GetObjectItemCaseSensitive(m, "id");
                const cJSON *ts = cJSON_GetObjectItemCaseSensitive(m, "ts");
                const cJSON *texts = cJSON_GetObjectItemCaseSensitive(m, "texts");
                if (!cJSON_IsString(id) || !texts)
                    continue;
                a.id = id->valuestring;
                a.ts = cJSON_IsNumber(ts) ? static_cast<long long>(ts->valuedouble) : 0;
                for (const char *k : {want, "en"})
                {
                    const cJSON *t = cJSON_GetObjectItemCaseSensitive(texts, k);
                    if (cJSON_IsString(t) && t->valuestring[0])
                    {
                        a.text = t->valuestring;
                        break;
                    }
                }
                if (a.text.empty() && texts->child && cJSON_IsString(texts->child))
                    a.text = texts->child->valuestring;
                if (!a.text.empty())
                    out.push_back(std::move(a));
            }
            cJSON_Delete(root);
        }
        std::sort(out.begin(), out.end(), [](const AppMsg &x, const AppMsg &y) { return x.ts < y.ts; });
        PPL_I("messages", "avvisi: %zu (%s)", out.size(), url.empty() ? "file locale" : url.c_str());
        ::pthread_mutex_lock(&self->gd_mx_);
        self->msgs_ = std::move(out);
        self->msgs_ready_ = true;
        ::pthread_mutex_unlock(&self->gd_mx_);
        return nullptr;
    }
    bool msg_seen(const std::string &id) const
    {
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/messages_seen.txt"), "rb"))
        {
            char line[256];
            while (std::fgets(line, sizeof(line), f))
            {
                std::string s(line);
                while (!s.empty() && (s.back() == '\\n' || s.back() == '\\r'))
                    s.pop_back();
                if (s == id)
                {
                    std::fclose(f);
                    return true;
                }
            }
            std::fclose(f);
        }
        return false;
    }
    void msg_seen_add(const std::string &id)
    {
        if (FILE *f = std::fopen(psplay::dp("/data/ps_play/messages_seen.txt"), "ab"))
        {
            std::fprintf(f, "%s\\n", id.c_str());
            std::fclose(f);
        }
    }
    void msg_pick()
    {
        if (msg_show_ || !msgs_ready_)
            return;
        ::pthread_mutex_lock(&gd_mx_);
        std::vector<AppMsg> v = msgs_;
        ::pthread_mutex_unlock(&gd_mx_);
        for (const AppMsg &m : v)
            if (!msg_seen(m.id))
            {
                msg_cur_ = m;
                msg_show_ = true;
                return;
            }
        msgs_ready_ = false; // tutti gia' letti: non ricontrollare a ogni frame
    }
    void draw_message(gfx::DrawList &list) const
    {
        if (!msg_show_ || page_ != Page::home)
            return;
        const ui::Fonts &fonts = context_.fonts;
        list.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0, Color::rgb(0x000000, 0.55f));
        const Rect card{460, 330, 1000, 380};
        list.shadow({card.x, card.y + 14, card.w, card.h}, 24, 40, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(card, 24, Color::rgb(0x0b0e17, 0.98f));
        list.bordered_rect(card, 24, Color::rgb(0x000000, 0.0f), 2, page_accent_.with_alpha(0.7f));
        ui::text(list, fonts.semibold, T("NOTICE", "AVVISO"), card.x + 44, card.y + 64, 20, page_accent_, gfx::Align::left, 3.0f);
        if (msg_cur_.ts > 0)
        {
            char d[32];
            const std::time_t t = static_cast<std::time_t>(msg_cur_.ts);
            std::tm tm {};
            localtime_r(&t, &tm);
            std::strftime(d, sizeof(d), "%d/%m/%Y %H:%M", &tm);
            ui::text(list, fonts.regular, d, card.x + card.w - 44, card.y + 64, 18, kWhite.with_alpha(0.45f), gfx::Align::right);
        }
        ui::paragraph(list, fonts.regular, msg_cur_.text.c_str(), card.x + 44, card.y + 130, 28, card.w - 88, 40, kWhite, 5);
        ui::text(list, fonts.regular, T("Cross: OK", "Croce: OK"), card.cx(), card.y + card.h - 34, 20,
                 kWhite.with_alpha(0.6f), gfx::Align::center);
    }

    // v7.42: immagini dei giochi PS5 (Title ID -> titolo, copertina, panoramica)''')
s = rep(s, '''    // v7.42: immagini dei titoli PS5
    mutable std::map<std::string, GameArt> art_;''', '''    // v7.42: avvisi in-app
    std::vector<AppMsg> msgs_;
    AppMsg msg_cur_;
    std::atomic<bool> msgs_ready_{false};
    bool msg_show_ = false;
    // v7.42: immagini dei titoli PS5
    mutable std::map<std::string, GameArt> art_;''')
save('src/concepts/psplay.cpp', s)
print('patch_v742_b_messages: ok')
