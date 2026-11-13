    // ======================= v1.005 b96: PS Play Social "C" (Lobby) =======================
    // Included inside class PsPlay (psplay.cpp). Replaces the style B Social page (bp kind 1) with the "C" design:
    // sections Lobby, Rooms, News, Friends, Profile; a room opens over them with its tabs Chat, Files, Members, Info.
    // Few controls, the same everywhere: D-pad moves, Cross does the obvious thing, OPTIONS lists everything else for
    // what is focused, Triangle writes or creates (message, post, share, search), L1/R1 sections (in a room: its tabs),
    // Circle goes back. Data comes from worker threads (psplay::social; server: docs/social/supabase_social_c.sql) and is
    // copied under sc_mx_. Limits (file size, cooldown, quotas) are the SERVER's: the page only shows them.
    enum ScSec { kScLobby = 0, kScRooms, kScNews, kScFriends, kScProfile, kScCount };
    enum ScTab { kScChat = 0, kScFiles, kScMembers, kScInfo, kScTabs };
    struct ScItem { std::string label, sub, action; bool danger = false; };
    struct ScCand { std::string label, sub, path, title_id, file_name; bool dir = false; long long size = 0; };
    struct ScChat
    {
        std::string gid, name, sub, faces, dm_uid, category, role;
        bool global = false, dm = false, priv = true;
        int online = 0, members = 0, unread = 0;
        long long avatar_v = 0;
        bool muted = false, mod = false;   // b100: muted (no badge, no notice); mod = a moderator reading it, without a trace
        long long cleared = 0;             // b100: "delete for me": the messages up to this one are hidden (for me only)
    };
    // view state (UI thread)
    int sc_sec_ = kScLobby, sc_tab_ = kScChat, sc_zone_ = 0;
    int sc_fsel_ = 0, sc_lrsel_ = 0, sc_mysel_ = 0, sc_dsel_ = 0, sc_nsel_ = 0, sc_posel_ = 0, sc_flsel_ = 0, sc_frsel_ = 0, sc_prsel_ = 0;
    int sc_msel_ = 0, sc_filesel_ = 0, sc_memsel_ = 0, sc_infosel_ = 0;
    bool sc_room_open_ = false;
    ScChat sc_room_;
    std::string sc_cat_, sc_query_;         // Rooms > Discover: category ("" = all) and the searched text
    std::string sc_file_kind_;              // Files: the type shown ("" = all)
    bool sc_menu_ = false;
    int sc_menu_sel_ = 0;
    std::string sc_menu_title_;
    std::vector<ScItem> sc_menu_items_;
    bool sc_share_ = false;
    int sc_share_kind_ = 0, sc_share_sel_ = 0;
    bool sc_card_open_ = false;
    long long sc_reply_ = 0;                // the message the next text answers
    std::string sc_reply_user_, sc_kbd_arg_;
    int sc_kbd_mode_ = 0;                   // target 289: 0 post, 1 comment, 2 a username to add
    float sc_note_t_ = -100.0f, sc_poll_t_ = -100.0f, sc_base_t_ = -100.0f, sc_pres_t_ = -100.0f, sc_gpres_t_ = -100.0f;
    std::string sc_note_shown_;
    std::atomic<bool> sc_trash_done_{false};
    std::atomic<bool> sc_reload_base_{false}, sc_reload_room_{false}, sc_reload_news_{false};
    double sc_allow_at_ = 0.0;              // guarded: when sc_allow_ was read (steady seconds), for the live countdown
    static double sc_now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    // data (guarded by sc_mx_)
    mutable std::mutex sc_mx_;
    std::vector<psplay::social::LobbyFriend> sc_lobby_;
    std::vector<ScChat> sc_chats_;          // the global chat, my rooms, my private chats
    std::vector<psplay::social::Room> sc_disc_;
    std::vector<psplay::social::Person> sc_people_;    // my_friends: requests, friends, sent
    std::vector<psplay::social::Sugg> sc_sugg_;
    std::vector<psplay::social::Blocked> sc_blocks_;
    std::vector<psplay::social::Notif> sc_notifs_;
    std::vector<psplay::social::Post> sc_posts_;
    std::map<std::string, int> sc_unread_;
    std::map<std::string, psplay::social::ChatPref> sc_cpref_;        // b100: per chat ("global" or a room id), shared with the web site
    std::map<std::string, psplay::social::LastPlayed> sc_lp_;         // b100: friends' games
    std::vector<psplay::social::Seen> sc_seen_;                       // b100: read receipts of the open room
    std::string sc_seen_gid_ = "\x01";
    std::vector<psplay::social::ModRoom> sc_modrooms_;                // b100: moderators, every room
    psplay::social::Prefs sc_prefs_;
    psplay::social::Card sc_me_, sc_other_;
    std::string sc_avatar_, sc_note_;
    psplay::social::RoomInfo sc_info_;
    std::string sc_info_gid_ = "\x01";
    std::vector<psplay::social::RMsg> sc_msgs_;
    std::string sc_msgs_gid_ = "\x01";
    std::vector<psplay::social::RFile> sc_files_;
    std::vector<psplay::social::Member> sc_members_;
    psplay::social::Allowance sc_allow_;
    std::vector<ScCand> sc_cands_;
    ScChat sc_want_;                        // a room a worker wants opened (dm made, room joined / created)
    bool sc_want_on_ = false, sc_srv_old_ = false, sc_loaded_c_ = false;
    std::atomic<int> sc_busy_base_{0}, sc_busy_room_{0}, sc_busy_misc_{0};
    std::atomic<bool> sc_sharing_{false}, sc_scanning_{false};
    std::map<std::string, int> sc_dm_seen_;   // guarded by bp_mx_: the unread counts at the last check (private-message notices)
    bool sc_dm_seeded_ = false;               // guarded by bp_mx_

    // ---- small helpers
    static Color sc_col(std::uint32_t hex, float a = 1.0f) { return Color::rgb(hex, a); }
    static std::string sc_size(long long b)
    {
        char t[32];
        const double mb = static_cast<double>(b) / (1024.0 * 1024.0);
        if (b >= 1024LL * 1024) std::snprintf(t, sizeof t, std::fabs(mb - std::round(mb)) < 0.05 ? "%.0f MB" : "%.1f MB", mb);
        else if (b >= 1024) std::snprintf(t, sizeof t, "%lld KB", b / 1024);
        else std::snprintf(t, sizeof t, "%lld B", b);
        std::string s = t;
        for (char &c : s) if (c == '.') c = ',';
        return s;
    }
    std::string sc_role_name(const std::string &r) const
    {
        if (r == "owner") return T("Founder", "Fondatore");
        if (r == "admin") return "Admin";
        if (r == "mod") return T("Moderator", "Moderatore");
        return T("Member", "Membro");
    }
    static int sc_rank(const std::string &r) { return r == "owner" ? 4 : r == "admin" ? 3 : r == "mod" ? 2 : r.empty() ? 0 : 1; }
    std::string sc_cat_name(const std::string &c) const
    {
        if (c == "help") return T("Help", "Aiuto");
        if (c == "retro") return "Retro";
        if (c == "homebrew") return "Homebrew";
        if (c == "film") return T("Films and series", "Film e serie");
        if (c == "music") return T("Music", "Musica");
        if (c == "other") return T("Other", "Altro");
        return T("All", "Tutte");
    }
    std::string sc_kind_name(const std::string &k) const
    {
        if (k == "save") return T("Save", "Salvataggio");
        if (k == "cheats") return T("Cheats", "Trucchi");
        if (k == "theme") return T("Theme", "Tema");
        if (k == "screenshot") return "Screenshot";
        if (k == "settings") return T("Settings", "Impostazioni");
        return T("All", "Tutti");
    }
    std::string sc_kind_plural(const std::string &k) const
    {
        if (k == "save") return T("Saves", "Salvataggi");
        if (k == "cheats") return T("Cheats", "Trucchi");
        if (k == "theme") return T("Themes", "Temi");
        if (k == "screenshot") return "Screenshot";
        if (k == "settings") return T("Settings", "Impostazioni");
        return T("All", "Tutti");
    }
    static const char *sc_kind_tag(const std::string &k) { return k == "save" ? "SAV" : k == "cheats" ? "TRU" : k == "theme" ? "TEM" : k == "screenshot" ? "IMG" : "IMP"; }
    static Color sc_kind_col(const std::string &k)
    {
        return Color::rgb(k == "save" ? 0x4f7cff : k == "cheats" ? 0x12c2a3 : k == "theme" ? 0x6b5bd6 : k == "screenshot" ? 0xff6fae : 0xffb84d);
    }
    // the server's short codes ("cooldown:102") as a sentence
    std::string sc_err(const std::string &e) const
    {
        auto num = [&](const char *code) -> long long {
            const std::size_t n = std::strlen(code);
            return e.size() > n && e.compare(0, n, code) == 0 && e[n] == ':' ? std::atoll(e.c_str() + n + 1) : -1;
        };
        auto mmss = [](long long s) { char t[16]; std::snprintf(t, sizeof t, "%lld:%02lld", s / 60, s % 60); return std::string(t); };
        long long v;
        if ((v = num("cooldown")) >= 0) return std::string(T("You can share again in ", "Puoi condividere di nuovo tra ")) + mmss(v);
        if ((v = num("day_files")) >= 0) return std::string(T("You shared ", "Oggi hai gia' condiviso ")) + std::to_string(v) + T(" files today: try tomorrow", " file: riprova domani");
        if ((v = num("day_bytes")) >= 0) return std::string(T("You shared ", "Oggi hai gia' condiviso ")) + sc_size(v) + T(" today: try tomorrow", ": riprova domani");
        if ((v = num("user_full")) >= 0) return std::string(T("Your live files reach ", "I tuoi file attivi arrivano a ")) + sc_size(v) + T(": delete one or wait until one expires", ": cancellane uno o aspetta che uno scada");
        if ((v = num("room_full")) >= 0) return std::string(T("The room's file space is full (", "Lo spazio file della stanza e' pieno (")) + sc_size(v) + ")";
        if ((v = num("too_big")) >= 0) return std::string(T("Too big: at most ", "Troppo grande: al massimo ")) + sc_size(v) + T(" once compressed", " dopo la compressione");
        if ((v = num("pins_full")) >= 0) return std::string(T("Already ", "Ci sono gia' ")) + std::to_string(v) + T(" pinned files", " file fissati");
        if ((v = num("slow")) >= 0) return std::string(T("Slow mode: write again in ", "Modalita' lenta: scrivi di nuovo tra ")) + std::to_string(v) + " s";
        if (e == "global_full") return T("PS Play's shared space is nearly full: try again in a few days", "Lo spazio condiviso di PS Play e' quasi pieno: riprova tra qualche giorno");
        if (e == "policy_admins") return T("In this room only the admins share files", "In questa stanza condividono file solo gli admin");
        if (e == "policy_new") return T("You can share files here after 3 days in the room", "Potrai condividere file qui dopo 3 giorni nella stanza");
        if (e == "muted") return T("You are muted in this room for now", "Per ora sei silenziato in questa stanza");
        if (e == "slow down") return T("You are writing too fast: wait a moment", "Stai scrivendo troppo in fretta: aspetta un attimo");
        if (e == "not_member") return T("You are not in this room", "Non sei in questa stanza");
        if (e == "dl_day") return T("You reached today's downloads: try tomorrow", "Hai raggiunto i download di oggi: riprova domani");
        if (e == "banned_room") return T("You were blocked in this room", "Sei stato bloccato in questa stanza");
        if (e == "not_accepting") return T("This person accepts no friend requests", "Questa persona non accetta richieste di amicizia");
        if (e == "rooms_only") return T("This person accepts requests only from people in their rooms", "Accetta richieste solo da chi e' nelle sue stanze");
        if (e == "post_slow") return T("Wait a minute before the next post", "Aspetta un minuto prima del prossimo post");
        if (e == "post_day") return T("You wrote 20 posts today", "Oggi hai gia' scritto 20 post");
        if (e == "group not found") return T("Room not found (is the code right?)", "Stanza non trovata (il codice e' giusto?)");
        if (e == "only the group admins") return T("Only the room's admins can do this", "Solo gli admin della stanza possono farlo");
        if (e == "only the owner names admins") return T("Only the founder names admins", "Solo il fondatore nomina gli admin");
        if (e == "not allowed" || e == "not on yourself") return T("You can't do this", "Non puoi farlo");
        if (e == "user not found") return T("No user with this name", "Nessun utente con questo nome");
        if (e == "blocked") return T("Blocked: one of you blocked the other", "Bloccato: uno dei due ha bloccato l'altro");
        if (e == "only friends can chat in private") return T("Private chats are between friends", "Le chat private sono tra amici");
        if (e == "social" || e.find("not enabled") != std::string::npos || e.find("not allowed for this account") != std::string::npos)
            return T("Social is off for this account: accept the rules in Profile", "Social spento per questo account: accetta le regole nel Profilo");
        if (e.find("Could not find the function") != std::string::npos)
            return T("The Social server needs its update (supabase_social_c.sql)", "Il server Social va aggiornato (supabase_social_c.sql)");
        return e;
    }
    void sc_note(const std::string &t)
    {
        std::lock_guard<std::mutex> lk(sc_mx_);
        sc_note_ = t;
    }
    static bool sc_is_title_id(const std::string &s)
    {
        if (s.size() != 9) return false;
        for (int i = 0; i < 4; ++i) if (s[static_cast<std::size_t>(i)] < 'A' || s[static_cast<std::size_t>(i)] > 'Z') return false;
        for (int i = 4; i < 9; ++i) if (!std::isdigit(static_cast<unsigned char>(s[static_cast<std::size_t>(i)]))) return false;
        return true;
    }
    static void sc_mkdirs(const std::string &path)
    {
        std::string cur;
        for (std::size_t i = 0; i < path.size(); ++i)
        {
            cur.push_back(path[i]);
            if ((path[i] == '/' && i > 0) || i + 1 == path.size()) ::mkdir(cur.c_str(), 0777);
        }
    }
    // what PS Play is doing, for the friends' Lobby (the server hides it if "show what I'm doing" is off)
    // b100: "2026-11-11T16:43:00.123+00:00" (the server's time) -> seconds since 1970, without timegm
    static long long sc_iso_epoch(const std::string &s)
    {
        int Y = 0, M = 0, D = 0, h = 0, mi = 0, se = 0;
        if (std::sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &mi, &se) < 5 || M < 1 || M > 12) return 0;
        Y -= M <= 2;
        const long long era = (Y >= 0 ? Y : Y - 399) / 400;
        const long long yoe = Y - era * 400;
        const long long doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1;
        const long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        long long t = (era * 146097 + doe - 719468) * 86400LL + h * 3600LL + mi * 60LL + se;
        const std::size_t p = s.size() > 19 ? s.find_first_of("+-", 19) : std::string::npos;
        int oh = 0, om = 0;
        if (p != std::string::npos && std::sscanf(s.c_str() + p + 1, "%d:%d", &oh, &om) >= 1) t -= (s[p] == '-' ? -1 : 1) * (oh * 3600LL + om * 60LL);
        return t;
    }
    // b100: "Playing X, since 17:43" for 3 hours, then "Last game: X, yesterday at 17:43" (friends_last_played)
    std::string sc_play_text(const psplay::social::LastPlayed &l) const
    {
        const long long st = sc_iso_epoch(l.at);
        if (l.title.empty() || st <= 0) return std::string();
        const std::time_t now = std::time(nullptr), stt = static_cast<std::time_t>(st);
        std::tm a{}, b{};
        localtime_r(&stt, &a);
        localtime_r(&now, &b);
        char hm[16];
        std::snprintf(hm, sizeof hm, "%02d:%02d", a.tm_hour, a.tm_min);
        if (now - st < 3 * 3600) return std::string(T("Playing ", "Sta giocando a ")) + l.title + T(", since ", ", dalle ") + hm;
        const bool today = a.tm_year == b.tm_year && a.tm_yday == b.tm_yday;
        const bool yday = (a.tm_year == b.tm_year && b.tm_yday - a.tm_yday == 1) || (b.tm_yday == 0 && a.tm_mon == 11 && a.tm_mday == 31);
        char dm[16];
        std::snprintf(dm, sizeof dm, "%d/%d ", a.tm_mday, a.tm_mon + 1);
        const std::string when = today ? std::string(T("today at ", "oggi alle ")) : yday ? std::string(T("yesterday at ", "ieri alle ")) : std::string(dm) + T("at ", "alle ");
        return std::string(T("Last game: ", "Ultimo gioco: ")) + l.title + ", " + when + hm;
    }
    std::string sc_activity_now() const
    {
        if (bp_kind() == 1)
        {
            if (sc_room_open_ && !sc_room_.dm && !sc_room_.mod) return std::string(T("in ", "in ")) + sc_room_.name;
            return T("in Social", "nel Social");
        }
        switch (page_)
        {
        case Page::stremio: return T("watching Stremio", "guarda Stremio");
        case Page::player: case Page::video: return T("watching a video", "guarda un video");
        case Page::music: return T("listening to music", "ascolta musica");
        case Page::emulators: return T("playing retro games", "gioca ai classici");
        case Page::games: case Page::gamedetail: return T("browsing the games", "sfoglia i giochi");
        case Page::iptv: return T("watching TV", "guarda la TV");
        case Page::gallery: return T("in the Gallery", "nella Galleria");
        case Page::shop: case Page::shopitem: return T("in the Shop", "nello Shop");
        case Page::saves: return T("managing saves", "gestisce i salvataggi");
        default: return T("in PS Play", "in PS Play");
        }
    }

    // ---- data: everything a worker reads lands under sc_mx_
    void sc_load_base()
    {
        if (sc_busy_base_.load() > 0) return;
        ++sc_busy_base_;
        std::thread([this] {
            psplay::log::thread_enter("social_c");
            namespace S = psplay::social;
            std::string err;
            std::vector<S::LobbyFriend> lob;
            const bool srv_ok = S::lobby_friends(lob, err);
            const bool old = !srv_ok && err.find("Could not find the function") != std::string::npos;
            std::vector<S::Room> rooms;
            S::my_rooms(rooms, err);
            std::vector<S::Dm> dms;
            S::my_dms(dms, err);
            std::map<std::string, S::Stat> st;
            S::group_stats({}, st, err);
            std::map<std::string, int> un;
            S::unread(un, err);
            std::vector<S::Person> ppl;
            S::my_friends(ppl, err);
            S::Prefs pr;
            S::my_prefs(pr, err);
            std::vector<S::Notif> ns;
            S::notifications(ns, err);
            std::map<std::string, S::ChatPref> cp;
            S::my_chat_prefs(cp, err);
            std::map<std::string, S::LastPlayed> lp;
            S::friends_last_played(lp, err);
            std::vector<S::ModRoom> mr;
            if (pr.role == "admin" || pr.role == "mod") S::mod_rooms(mr, err);
            auto apply_pref = [&cp](ScChat &c) {
                const auto f = cp.find(c.global ? std::string("global") : c.gid);
                if (f != cp.end()) { c.muted = f->second.muted; c.cleared = f->second.cleared; }
            };
            std::vector<ScChat> chats;
            {
                ScChat g;
                g.global = true;
                g.priv = false;
                g.name = T("Everyone on PS Play", "Tutti su PS Play");
                const auto f = st.find("");
                if (f != st.end()) { g.members = f->second.members; g.online = f->second.online; }
                const auto u = un.find("global");
                if (u != un.end()) g.unread = u->second;
                apply_pref(g);
                chats.push_back(g);
            }
            for (const auto &r : rooms)
            {
                ScChat c;
                c.gid = r.id; c.name = r.name; c.sub = r.desc; c.faces = r.faces; c.category = r.category; c.role = r.role;
                c.priv = r.priv; c.online = r.online; c.members = r.members;
                const auto u = un.find(r.id);
                if (u != un.end()) c.unread = u->second;
                apply_pref(c);
                if (c.cleared > 0 && c.unread == 0) continue;   // deleted for me: back when a newer message arrives
                chats.push_back(c);
            }
            for (const auto &d : dms)
            {
                ScChat c;
                c.gid = d.gid; c.name = d.name; c.dm = true; c.dm_uid = d.uid; c.avatar_v = d.avatar_v; c.online = d.online ? 1 : 0; c.members = 2;
                const auto u = un.find(d.gid);
                if (u != un.end()) c.unread = u->second;
                apply_pref(c);
                if (c.cleared > 0 && c.unread == 0) continue;
                chats.push_back(c);
            }
            std::string av;
            const std::string uid = S::user_id();
            if (!uid.empty())
            {
                long long v = pr.avatar_v > 0 ? pr.avatar_v : S::avatar_v_of(uid), lv = 0;
                if (FILE *vf = std::fopen(psplay::dp("/data/ps_play/config/social_avatar_v.txt"), "rb"))
                {   // the version saved here at the last upload (as style B did)
                    char who[80] = {0};
                    if (std::fscanf(vf, "%79s %lld", who, &lv) != 2 || uid != who) lv = 0;
                    std::fclose(vf);
                }
                if (lv > v) v = lv;
                if (v > 0) av = S::avatar_url(uid, v);
            }
            {
                std::lock_guard<std::mutex> lk(sc_mx_);
                sc_srv_old_ = old;
                if (srv_ok) sc_lobby_ = std::move(lob);
                sc_chats_ = std::move(chats);
                sc_unread_ = std::move(un);
                sc_people_ = std::move(ppl);
                sc_prefs_ = pr;
                sc_notifs_ = std::move(ns);
                sc_cpref_ = std::move(cp);
                sc_lp_ = std::move(lp);
                sc_modrooms_ = std::move(mr);
                sc_avatar_ = av;
                sc_loaded_c_ = true;
            }
            if (!sc_trash_done_.exchange(true))
            {   // once a session: the files of mine that expired leave the storage for real (only the API can do that)
                std::string e2;
                const int n = S::trash_clean(e2);
                if (n > 0) PPL_I("social", "trash: %d expired files deleted", n);
            }
            --sc_busy_base_;
        }).detach();
    }
    void sc_load_disc()
    {
        ++sc_busy_misc_;
        const std::string cat = sc_cat_, query = sc_query_;
        std::thread([this, cat, query] {
            psplay::log::thread_enter("social_c");
            std::vector<psplay::social::Room> v;
            std::string err;
            if (!psplay::social::rooms_discover(cat, query, v, err)) sc_note(sc_err(err));
            { std::lock_guard<std::mutex> lk(sc_mx_); sc_disc_ = std::move(v); }
            --sc_busy_misc_;
        }).detach();
    }
    void sc_load_news()
    {
        ++sc_busy_misc_;
        std::thread([this] {
            psplay::log::thread_enter("social_c");
            namespace S = psplay::social;
            std::vector<S::Notif> ns;
            std::vector<S::Post> ps;
            std::string err;
            S::notifications(ns, err);
            S::feed(0, false, ps, err);
            { std::lock_guard<std::mutex> lk(sc_mx_); sc_notifs_ = std::move(ns); sc_posts_ = std::move(ps); }
            --sc_busy_misc_;
        }).detach();
    }
    void sc_load_friends()
    {
        ++sc_busy_misc_;
        std::thread([this] {
            psplay::log::thread_enter("social_c");
            namespace S = psplay::social;
            std::vector<S::Person> ppl;
            std::vector<S::Sugg> sg;
            std::vector<S::Blocked> bl;
            std::vector<S::LobbyFriend> lob;
            std::string err;
            S::my_friends(ppl, err);
            S::friend_suggestions(sg, err);
            S::my_blocks(bl, err);
            const bool lok = S::lobby_friends(lob, err);
            std::lock_guard<std::mutex> lk(sc_mx_);
            sc_people_ = std::move(ppl);
            sc_sugg_ = std::move(sg);
            sc_blocks_ = std::move(bl);
            if (lok) sc_lobby_ = std::move(lob);
            --sc_busy_misc_;
        }).detach();
    }
    void sc_load_profile()
    {
        ++sc_busy_misc_;
        std::thread([this] {
            psplay::log::thread_enter("social_c");
            psplay::social::Card c;
            psplay::social::Prefs p;
            std::string err;
            const bool ok = psplay::social::profile_card("", c, err);
            const bool pok = psplay::social::my_prefs(p, err);
            std::lock_guard<std::mutex> lk(sc_mx_);
            if (ok) sc_me_ = c;
            if (pok) sc_prefs_ = p;
            --sc_busy_misc_;
        }).detach();
    }
    void sc_open_card(const std::string &uid)
    {
        sc_card_open_ = true;
        { std::lock_guard<std::mutex> lk(sc_mx_); sc_other_ = psplay::social::Card(); sc_other_.id = uid; }
        std::thread([this, uid] {
            psplay::log::thread_enter("social_c");
            psplay::social::Card c;
            std::string err;
            if (psplay::social::profile_card(uid, c, err)) { std::lock_guard<std::mutex> lk(sc_mx_); if (sc_other_.id == uid) sc_other_ = c; }
            else sc_note(sc_err(err));
        }).detach();
    }
    // the open room: what = 1 info + members, 2 messages, 4 files, 8 allowance (bits)
    void sc_load_room(int what)
    {
        if (!sc_room_open_) return;
        ++sc_busy_room_;
        const ScChat r = sc_room_;
        std::thread([this, r, what] {
            psplay::log::thread_enter("social_c");
            namespace S = psplay::social;
            std::string err;
            const std::string gid = r.global ? std::string() : r.gid;
            S::RoomInfo info;
            std::vector<S::Member> mem;
            std::vector<S::RMsg> msgs;
            std::vector<S::RFile> files;
            S::Allowance al;
            bool okm = false, okf = false, oka = false, oki = false, okmem = false;
            if ((what & 1) && !r.global)
            {
                oki = !r.dm && S::room_info(gid, info, err);
                okmem = S::room_members(gid, mem, err);
            }
            if (what & 2)
            {
                okm = S::room_messages(gid, 0, 60, msgs, err);
                if (!okm) sc_note(sc_err(err));
                else if (!msgs.empty() && !r.mod) S::mark_read(gid, msgs.back().id);   // b100: a moderator's reading leaves no trace
                if (okm && !r.mod && r.cleared > 0)
                    msgs.erase(std::remove_if(msgs.begin(), msgs.end(), [&r](const S::RMsg &m) { return m.id <= r.cleared; }), msgs.end());
            }
            std::vector<S::Seen> seen;
            const bool oks = (what & 2) && !r.global && !r.mod && S::room_seen(gid, seen, err);
            std::string kind;
            { std::lock_guard<std::mutex> lk(sc_mx_); kind = sc_file_kind_; }
            if (what & 4) okf = S::room_files(gid, kind, files, err);
            if (what & 8) oka = S::share_allowance(gid, al, err);
            {
                std::lock_guard<std::mutex> lk(sc_mx_);
                if (!sc_room_open_ || sc_room_.gid != r.gid || sc_room_.global != r.global) { --sc_busy_room_; return; }
                if (oki) { sc_info_ = info; sc_info_gid_ = r.gid; }
                if (okmem) sc_members_ = std::move(mem);
                if (okm) { sc_msgs_ = std::move(msgs); sc_msgs_gid_ = r.global ? std::string("global") : r.gid; }
                if (oks) { sc_seen_ = std::move(seen); sc_seen_gid_ = r.gid; }
                if (okf) sc_files_ = std::move(files);
                if (oka) { sc_allow_ = al; sc_allow_at_ = sc_now(); }
            }
            --sc_busy_room_;
        }).detach();
    }
    void sc_open_room(const ScChat &c)
    {
        sc_room_ = c;
        sc_room_open_ = true;
        sc_tab_ = kScChat;
        sc_msel_ = 0;
        sc_filesel_ = sc_memsel_ = sc_infosel_ = 0;
        sc_reply_ = 0;
        sc_file_kind_.clear();
        {
            std::lock_guard<std::mutex> lk(sc_mx_);
            sc_msgs_.clear(); sc_msgs_gid_ = "\x01";
            sc_seen_.clear(); sc_seen_gid_ = "\x01";
            sc_files_.clear(); sc_members_.clear();
            sc_info_ = psplay::social::RoomInfo(); sc_info_gid_ = "\x01";
            sc_allow_ = psplay::social::Allowance();
        }
        sc_poll_t_ = clock_;
        sc_load_room(1 | 2 | 4 | 8);
        sc_pres_t_ = -100.0f;   // the friends see the room at the next ping
    }
    void sc_close_room()
    {
        sc_room_open_ = false;
        sc_share_ = false;
        sc_base_t_ = -100.0f;   // fresh counts in the Lobby
    }
    // a worker's job; then optionally a reload (1 base, 2 room, 4 news, 8 friends, 16 profile, 32 discover)
    void sc_job(std::function<bool(std::string &, std::string &)> fn, int reload)
    {
        ++sc_busy_misc_;
        std::thread([this, fn, reload] {
            psplay::log::thread_enter("social_c");
            std::string note, err;
            if (!fn(note, err)) note = sc_err(err);
            if (!note.empty()) sc_note(note);
            if (reload & 1) sc_reload_base_ = true;
            if (reload & 2) sc_reload_room_ = true;
            if (reload & 4) sc_reload_news_ = true;
            if (reload & 8) sc_reload_friends_ = true;
            if (reload & 16) sc_reload_profile_ = true;
            if (reload & 32) sc_reload_disc_ = true;
            if (reload & 64) sc_reload_info_ = true;
            --sc_busy_misc_;
        }).detach();
    }
    std::atomic<bool> sc_reload_friends_{false}, sc_reload_profile_{false}, sc_reload_disc_{false}, sc_reload_info_{false};
    void sc_want_open(const ScChat &c)
    {
        std::lock_guard<std::mutex> lk(sc_mx_);
        sc_want_ = c;
        sc_want_on_ = true;
    }

    // ---- the Options sheet: what can be done with what is focused (rows without an action are information)
    void sc_menu_open(const std::string &title, std::vector<ScItem> items, app::Feedback &feedback)
    {
        if (items.empty()) return;
        sc_menu_title_ = title;
        sc_menu_items_ = std::move(items);
        sc_menu_sel_ = 0;
        while (sc_menu_sel_ + 1 < static_cast<int>(sc_menu_items_.size()) && sc_menu_items_[static_cast<std::size_t>(sc_menu_sel_)].action.empty()) ++sc_menu_sel_;
        sc_menu_ = true;
        feedback.play(audio::Cue::modal_open, 0.8f);
    }
    void sc_kbd(int target, const char *title, const std::string &initial, app::Feedback &feedback)
    {
        kbd_title_ = title;
        kbd_open(target, feedback, initial);
    }
    // the chat lines of the open room (copy)
    std::vector<psplay::social::RMsg> sc_msgs_copy() const { std::lock_guard<std::mutex> lk(sc_mx_); return sc_msgs_; }
    std::string sc_my_role() const { std::lock_guard<std::mutex> lk(sc_mx_); return sc_room_.global ? std::string() : sc_info_.my_role; }

    void sc_exec(const std::string &a, app::Feedback &feedback)
    {
        namespace S = psplay::social;
        auto arg = [&](int i) -> std::string {   // "verb:a:b:c" -> the i-th part after the verb
            std::size_t p = a.find(':');
            for (int k = 0; k < i && p != std::string::npos; ++k) p = a.find(':', p + 1);
            if (p == std::string::npos) return std::string();
            const std::size_t e = a.find(':', p + 1);
            return a.substr(p + 1, e == std::string::npos ? std::string::npos : e - p - 1);
        };
        auto is = [&](const char *v) { const std::size_t n = std::strlen(v); return a.compare(0, n, v) == 0 && (a.size() == n || a[n] == ':'); };
        const std::string gid = sc_room_.global ? std::string() : sc_room_.gid;
        if (is("dm"))
        {   // a private chat with a friend: made on the server if new, then opened here
            const std::string uid = arg(0), name = arg(1);
            sc_job([this, uid, name](std::string &, std::string &err) {
                std::string g;
                if (!psplay::social::dm_open(uid, g, err)) return false;
                ScChat c; c.gid = g; c.name = name; c.dm = true; c.dm_uid = uid; c.members = 2;
                sc_want_open(c);
                return true;
            }, 1);
            return;
        }
        if (is("prof")) { sc_open_card(arg(0)); feedback.play(audio::Cue::open, 0.8f); return; }
        if (is("cmute"))
        {   // b100: mute / unmute a chat (shared with the web site)
            const std::string key = arg(0);
            const bool on = arg(1) == "1";
            sc_job([this, key, on](std::string &note, std::string &err) {
                if (!psplay::social::chat_pref_set(key, on ? 1 : 0, -1, err)) return false;
                note = on ? T("Chat muted: no badge, no notice", "Chat silenziata: niente contatori e avvisi") : T("Chat unmuted", "Chat riattivata");
                return true;
            }, 1);
            if (sc_room_open_) sc_room_.muted = on;
            return;
        }
        if (is("cclear"))
        {   // b100: delete a chat for me - the messages up to the newest are hidden for me; it comes back with a newer one
            const std::string key = arg(0);
            long long last = 0;
            const bool here = sc_room_open_ && (sc_room_.global ? std::string("global") : sc_room_.gid) == key;
            if (here) { std::lock_guard<std::mutex> lk(sc_mx_); for (const auto &m : sc_msgs_) last = std::max(last, m.id); }
            sc_job([this, key, last](std::string &note, std::string &err) {
                long long upto = last;
                if (upto <= 0)
                {
                    std::vector<psplay::social::RMsg> one;
                    if (!psplay::social::room_messages(key == "global" ? std::string() : key, 0, 1, one, err)) return false;
                    for (const auto &m : one) upto = std::max(upto, m.id);
                }
                if (upto <= 0) { note = T("The chat is already empty", "La chat e' gia' vuota"); return true; }
                if (!psplay::social::chat_pref_set(key, -1, upto, err)) return false;
                note = T("Chat deleted for you: the others keep it", "Chat eliminata per te: gli altri la tengono");
                return true;
            }, 1);
            if (here) sc_close_room();
            feedback.play(audio::Cue::back, 0.8f);
            return;
        }
        if (is("modrooms"))
        {   // b100: moderators - every room, read only and without a trace
            std::vector<psplay::social::ModRoom> mr;
            { std::lock_guard<std::mutex> lk(sc_mx_); mr = sc_modrooms_; }
            std::vector<ScItem> v;
            for (const auto &r : mr)
            {
                const std::string kind = r.dm ? T("Private chat", "Chat privata") : r.priv ? T("Private room", "Stanza privata") : T("Public room", "Stanza pubblica");
                v.push_back({r.dm ? (r.member_names.empty() ? kind : r.member_names) : r.name,
                             kind + "  \xC2\xB7  " + std::to_string(r.members) + T(" members", " membri") + (r.last_at.size() >= 16 ? std::string("  \xC2\xB7  ") + r.last_at.substr(0, 10) : std::string()),
                             "modopen:" + r.id});
            }
            if (v.empty()) v.push_back({T("No room yet", "Ancora nessuna stanza"), "", ""});
            sc_menu_open(T("Moderation: every room", "Moderazione: tutte le stanze"), std::move(v), feedback);
            return;
        }
        if (is("modopen"))
        {
            const std::string id = arg(0);
            ScChat c;
            {
                std::lock_guard<std::mutex> lk(sc_mx_);
                for (const auto &r : sc_modrooms_)
                    if (r.id == id) { c.gid = r.id; c.name = r.dm ? (r.member_names.empty() ? std::string("DM") : r.member_names) : r.name; c.dm = r.dm; c.priv = r.priv; c.members = r.members; }
            }
            if (c.gid.empty()) return;
            bool member = false;
            { std::lock_guard<std::mutex> lk(sc_mx_); for (const auto &x : sc_chats_) member = member || (!x.global && x.gid == id); }
            c.mod = !member;   // a room of mine opens as usual
            sc_open_room(c);
            feedback.play(audio::Cue::open, 0.8f);
            return;
        }
        if (is("inv"))
        {   // invite a friend: which of my rooms
            const std::string uid = arg(0);
            std::vector<ScItem> v;
            std::vector<ScChat> cs;
            { std::lock_guard<std::mutex> lk(sc_mx_); cs = sc_chats_; }
            for (const auto &c : cs) if (!c.global && !c.dm) v.push_back({c.name, std::to_string(c.members) + T(" members", " membri"), "invto:" + c.gid + ":" + uid});
            if (v.empty()) v.push_back({T("You are in no room yet", "Non sei ancora in nessuna stanza"), "", ""});
            sc_menu_open(T("Invite to a room", "Invita in una stanza"), std::move(v), feedback);
            return;
        }
        if (is("invto")) { const std::string g = arg(0), u = arg(1); sc_job([g, u, this](std::string &note, std::string &err) { if (!psplay::social::room_invite(g, u, err)) return false; note = T("Invite sent", "Invito inviato"); return true; }, 0); return; }
        if (is("fradd")) { const std::string u = arg(0); sc_job([u, this](std::string &note, std::string &err) { std::string r; if (!psplay::social::friend_request(u, r, err)) return false; note = r == "friends" ? T("You are friends now", "Ora siete amici") : T("Request sent", "Richiesta inviata"); return true; }, 1 | 8); return; }
        if (is("fracc")) { const std::string u = arg(0); sc_job([u, this](std::string &note, std::string &err) { if (!psplay::social::friend_answer(u, true, err)) return false; note = T("You are friends now", "Ora siete amici"); return true; }, 1 | 4 | 8); return; }
        if (is("frrej")) { const std::string u = arg(0); sc_job([u](std::string &, std::string &err) { return psplay::social::friend_answer(u, false, err); }, 1 | 4 | 8); return; }
        if (is("frrm")) { const std::string u = arg(0); sc_job([u, this](std::string &note, std::string &err) { if (!psplay::social::friend_remove(u, err)) return false; note = T("Removed from friends", "Tolto dagli amici"); return true; }, 1 | 8); return; }
        if (is("block")) { const std::string u = arg(0); sc_card_open_ = false; sc_job([u, this](std::string &note, std::string &err) { if (!psplay::social::block(u, err)) return false; note = T("Blocked: you won't see them any more", "Bloccato: non lo vedrai piu'"); return true; }, 1 | 2 | 8); return; }
        if (is("unblock")) { const std::string u = arg(0); sc_job([u, this](std::string &note, std::string &err) { if (!psplay::social::unblock(u, err)) return false; note = T("Unblocked", "Sbloccato"); return true; }, 8); return; }
        if (is("report"))
        {
            const std::string u = arg(0), m = arg(1);
            std::vector<ScItem> v{{T("Spam or advertising", "Spam o pubblicita'"), "", "rep2:" + u + ":" + m + ":spam"},
                                  {T("Insults or harassment", "Insulti o molestie"), "", "rep2:" + u + ":" + m + ":harassment"},
                                  {T("Content not allowed", "Contenuto non permesso"), "", "rep2:" + u + ":" + m + ":content"},
                                  {T("Something else", "Altro"), "", "rep2:" + u + ":" + m + ":other"}};
            sc_menu_open(T("Report: why?", "Segnala: perche'?"), std::move(v), feedback);
            return;
        }
        if (is("rep2")) { const std::string u = arg(0), r = arg(2); const long long m = std::atoll(arg(1).c_str()); sc_job([u, r, m, this](std::string &note, std::string &err) { if (!psplay::social::report(r, m, u, err)) return false; note = T("Reported: the moderators will look at it", "Segnalato: i moderatori controlleranno"); return true; }, 0); return; }
        // ---- rooms
        if (is("open"))
        {
            const std::string g = arg(0);
            std::vector<ScChat> cs;
            { std::lock_guard<std::mutex> lk(sc_mx_); cs = sc_chats_; }
            for (const auto &c : cs) if ((g == "global" && c.global) || (!c.global && c.gid == g)) { sc_open_room(c); feedback.play(audio::Cue::open, 0.8f); return; }
            return;
        }
        if (is("join"))
        {
            const std::string g = arg(0);
            std::string name;
            { std::lock_guard<std::mutex> lk(sc_mx_); for (const auto &r : sc_disc_) if (r.id == g) name = r.name; }
            sc_job([this, g, name](std::string &note, std::string &err) {
                if (!psplay::social::room_join(g, err)) return false;
                ScChat c; c.gid = g; c.name = name; c.priv = false;
                sc_want_open(c);
                note = std::string(T("You joined ", "Sei entrato in ")) + name;
                return true;
            }, 1 | 32);
            return;
        }
        if (is("leave"))
        {
            const std::string g = arg(0);
            sc_close_room();
            sc_job([g, this](std::string &note, std::string &err) { if (!psplay::social::group_leave(g, err)) return false; note = T("You left the room", "Sei uscito dalla stanza"); return true; }, 1 | 32);
            return;
        }
        if (is("rdel"))
        {
            std::vector<ScItem> v{{T("Yes, delete it for everyone", "Si', eliminala per tutti"), T("Messages and files go too", "Vanno via anche messaggi e file"), "rdel2:" + arg(0), true},
                                  {T("No, keep it", "No, tienila"), "", "close"}};
            sc_menu_open(T("Delete the room?", "Eliminare la stanza?"), std::move(v), feedback);
            return;
        }
        if (is("rdel2"))
        {
            const std::string g = arg(0);
            sc_close_room();
            sc_job([g, this](std::string &note, std::string &err) {
                std::string out;
                const int st = psplay::social::rest("DELETE", "groups?id=eq." + g, "", out, err);
                if (st / 100 != 2) return false;
                note = T("Room deleted", "Stanza eliminata");
                return true;
            }, 1 | 32);
            return;
        }
        if (a == "mkroom") { sc_kbd(281, T("Name of the new room", "Nome della nuova stanza"), "", feedback); return; }
        if (is("mkroom2"))
        {
            const bool priv = arg(0) == "priv";
            const std::string name = sc_kbd_arg_;
            sc_job([this, name, priv](std::string &note, std::string &err) {
                std::string id;
                if (!psplay::social::room_create(name, priv, "", id, err)) return false;
                ScChat c; c.gid = id; c.name = name; c.priv = priv; c.role = "owner"; c.members = 1;
                sc_want_open(c);
                note = std::string(T("Room made: ", "Stanza creata: ")) + name;
                return true;
            }, 1 | 32);
            return;
        }
        if (a == "joincode") { sc_kbd(282, T("The room's invite code", "Il codice invito della stanza"), "", feedback); return; }
        if (a == "rsearch") { sc_kbd(283, T("Search a room", "Cerca una stanza"), sc_query_, feedback); return; }
        if (is("rcat")) { sc_cat_ = arg(0); sc_dsel_ = 0; sc_load_disc(); return; }
        // ---- the open room
        if (a == "write") { sc_reply_ = 0; sc_kbd(280, sc_room_.dm ? T("Write a message", "Scrivi un messaggio") : T("Write to the room", "Scrivi nella stanza"), "", feedback); return; }
        if (is("reply"))
        {
            sc_reply_ = std::atoll(arg(0).c_str());
            sc_reply_user_ = arg(1);
            const std::string t = std::string(T("Reply to ", "Rispondi a ")) + sc_reply_user_;
            kbd_title_ = t;
            kbd_open(286, feedback, std::string());
            return;
        }
        if (is("mention")) { sc_reply_ = 0; sc_kbd(280, T("Write to the room", "Scrivi nella stanza"), "@" + arg(0) + " ", feedback); return; }
        if (is("react"))
        {
            const long long m = std::atoll(arg(0).c_str());
            const std::string k = arg(1);
            sc_job([m, k](std::string &, std::string &err) { bool on = false; return psplay::social::react(m, k, on, err); }, 2);
            feedback.play(audio::Cue::toggle, 0.8f);
            return;
        }
        if (is("pin")) { const long long m = std::atoll(arg(0).c_str()); sc_job([gid, m, this](std::string &note, std::string &err) { if (!psplay::social::pin_message(gid, m, err)) return false; note = m ? T("Message pinned", "Messaggio fissato") : T("Message unpinned", "Messaggio tolto dai fissati"); return true; }, 64); return; }
        if (is("mdel")) { const long long m = std::atoll(arg(0).c_str()); sc_job([m, this](std::string &note, std::string &err) { if (!psplay::social::message_delete(m, err)) return false; note = T("Message deleted", "Messaggio eliminato"); return true; }, 2); return; }
        if (a == "share") { sc_share_open(feedback); return; }
        if (is("fget")) { sc_download(arg(0)); return; }
        if (is("fpin")) { const std::string f = arg(0); const bool on = arg(1) == "1"; sc_job([f, on, this](std::string &note, std::string &err) { if (!psplay::social::share_pin(f, on, err)) return false; note = on ? T("Pinned: it won't expire", "Fissato: non scadra'") : T("Unpinned: it expires in 30 days", "Tolto: scadra' tra 30 giorni"); return true; }, 2); sc_load_room(4 | 8); return; }
        if (is("fdel")) { const std::string f = arg(0); sc_job([f, this](std::string &note, std::string &err) { if (!psplay::social::share_delete(f, err)) return false; note = T("File deleted", "File eliminato"); return true; }, 2); sc_load_room(4 | 8); return; }
        if (is("fkind")) { { std::lock_guard<std::mutex> lk(sc_mx_); sc_file_kind_ = arg(0); } sc_filesel_ = 0; sc_load_room(4); return; }
        if (is("mact"))
        {
            const std::string u = arg(0), act = arg(1);
            const int mins = std::atoi(arg(2).c_str());
            sc_job([gid, u, act, mins, this](std::string &note, std::string &err) {
                if (!psplay::social::member_action(gid, u, act, mins > 0 ? mins : 60, err)) return false;
                note = T("Done", "Fatto");
                return true;
            }, 64);
            return;
        }
        if (a == "rname") { sc_kbd(287, T("The room's name", "Il nome della stanza"), sc_room_.name, feedback); return; }
        if (a == "rdesc") { std::string d; { std::lock_guard<std::mutex> lk(sc_mx_); d = sc_info_.desc; } sc_kbd(288, T("The room's description", "La descrizione della stanza"), d, feedback); return; }
        if (is("rset"))
        {   // rset:<field>:<value> -> group_settings
            const std::string f = arg(0), v = arg(1);
            std::string j;
            if (f == "priv") j = std::string("\"p_private\":") + (v == "1" ? "true" : "false");
            else if (f == "cat") j = "\"p_category\":\"" + v + "\"";
            else if (f == "pol") j = "\"p_share_policy\":\"" + v + "\"";
            else if (f == "slow") j = "\"p_slow\":" + std::to_string(std::atoi(v.c_str()));
            sc_job([gid, j, this](std::string &note, std::string &err) { if (!psplay::social::room_settings(gid, j, err)) return false; note = T("Room updated", "Stanza aggiornata"); return true; }, 1 | 64);
            return;
        }
        if (a == "rcode") { sc_job([gid, this](std::string &note, std::string &err) { std::string c; if (!psplay::social::group_new_code(gid, c, err)) return false; note = std::string(T("New code: ", "Nuovo codice: ")) + c; return true; }, 64); return; }
        if (a == "rinvite")
        {   // which friend (not already in the room)
            std::vector<ScItem> v;
            std::vector<psplay::social::Person> ppl;
            std::vector<psplay::social::Member> mem;
            { std::lock_guard<std::mutex> lk(sc_mx_); ppl = sc_people_; mem = sc_members_; }
            for (const auto &p : ppl)
            {
                if (p.state != "friend") continue;
                bool in = false;
                for (const auto &m : mem) in = in || m.id == p.id;
                if (!in) v.push_back({p.name, p.online ? "online" : "", "invto:" + gid + ":" + p.id});
            }
            if (v.empty()) v.push_back({T("All your friends are here already (or you have none yet)", "I tuoi amici sono gia' qui (o non ne hai ancora)"), "", ""});
            sc_menu_open(T("Invite a friend", "Invita un amico"), std::move(v), feedback);
            return;
        }
        if (is("sub"))
        {   // a list of choices for one setting of the room
            const std::string f = arg(0);
            std::vector<ScItem> v;
            if (f == "cat") for (const char *c : {"help", "retro", "homebrew", "film", "music", "other"}) v.push_back({sc_cat_name(c), "", std::string("rset:cat:") + c});
            if (f == "pol")
            {
                v.push_back({T("Every member", "Tutti i membri"), "", "rset:pol:members"});
                v.push_back({T("Members for 3 days or more", "Membri da almeno 3 giorni"), T("Keeps spam out", "Tiene fuori lo spam"), "rset:pol:members3d"});
                v.push_back({T("Admins only", "Solo gli admin"), "", "rset:pol:admins"});
            }
            if (f == "slow") for (int s : {0, 5, 10, 30, 60, 300}) v.push_back({s ? std::to_string(s) + T(" seconds between messages", " secondi tra i messaggi") : std::string(T("Off", "Spenta")), "", "rset:slow:" + std::to_string(s)});
            if (f == "priv")
            {
                v.push_back({T("Private: with the code or an invite", "Privata: con il codice o un invito"), "", "rset:priv:1"});
                v.push_back({T("Public: anyone finds it in Discover", "Pubblica: chiunque la trova in Scopri"), "", "rset:priv:0"});
            }
            sc_menu_open(f == "cat" ? T("Category", "Categoria") : f == "pol" ? T("Who shares files", "Chi condivide file") : f == "slow" ? T("Slow mode", "Modalita' lenta") : T("Visibility", "Visibilita'"), std::move(v), feedback);
            return;
        }
        // ---- news
        if (a == "post") { sc_kbd_mode_ = 0; sc_kbd(289, T("Write a post", "Scrivi un post"), "", feedback); return; }
        if (is("post2"))
        {
            const bool pub = arg(0) == "pub";
            const std::string body = sc_kbd_arg_;
            sc_job([body, pub, this](std::string &note, std::string &err) { if (!psplay::social::post_create(body, pub, err)) return false; note = T("Posted", "Pubblicato"); return true; }, 4);
            return;
        }
        if (is("plike")) { const long long id = std::atoll(arg(0).c_str()); sc_job([id](std::string &, std::string &err) { bool on = false; return psplay::social::post_like(id, on, err); }, 4); feedback.play(audio::Cue::toggle, 0.8f); return; }
        if (is("pcom")) { sc_kbd_mode_ = 1; sc_kbd_arg_ = arg(0); sc_kbd(289, T("Write a comment", "Scrivi un commento"), "", feedback); return; }
        if (is("pcmts"))
        {
            const long long id = std::atoll(arg(0).c_str());
            sc_job([id, this](std::string &, std::string &err) {
                std::vector<psplay::social::Comment> cs;
                if (!psplay::social::post_comments(id, cs, err)) return false;
                std::vector<ScItem> v;
                if (cs.empty()) v.push_back({T("No comments yet", "Ancora nessun commento"), "", ""});
                for (const auto &c : cs) v.push_back({c.name + ": " + c.body, psplay::social::ago(c.when), ""});
                v.push_back({T("Write a comment", "Scrivi un commento"), "", "pcom:" + std::to_string(id)});
                std::lock_guard<std::mutex> lk(sc_mx_);
                sc_pending_menu_ = std::move(v);
                sc_pending_title_ = T("Comments", "Commenti");
                return true;
            }, 0);
            return;
        }
        if (is("pdel")) { const long long id = std::atoll(arg(0).c_str()); sc_job([id, this](std::string &note, std::string &err) { if (!psplay::social::post_delete(id, err)) return false; note = T("Post deleted", "Post eliminato"); return true; }, 4); return; }
        if (a == "nread") { sc_mark_news_read(); sc_note(T("All read", "Tutte lette")); return; }
        if (a == "frname") { sc_kbd_mode_ = 2; sc_kbd(289, T("The username of your friend", "Il nome utente del tuo amico"), "", feedback); return; }
        // ---- profile
        if (a == "status") { std::string s; { std::lock_guard<std::mutex> lk(sc_mx_); s = sc_prefs_.status; } sc_kbd(284, T("Your status (what are you up to?)", "Il tuo stato (cosa stai facendo?)"), s, feedback); return; }
        if (a == "bio") { std::string s; { std::lock_guard<std::mutex> lk(sc_mx_); s = sc_prefs_.bio; } sc_kbd(285, T("Your bio", "La tua biografia"), s, feedback); return; }
        if (is("showact")) { const bool on = arg(0) == "1"; sc_job([on, this](std::string &note, std::string &err) { if (!psplay::social::set_prefs(nullptr, &on, nullptr, err)) return false; note = on ? T("Friends see what you are doing", "Gli amici vedono cosa stai facendo") : T("Your activity is hidden", "La tua attivita' e' nascosta"); return true; }, 16); return; }
        if (is("freq")) { const std::string v = arg(0); sc_job([v, this](std::string &note, std::string &err) { if (!psplay::social::set_prefs(nullptr, nullptr, &v, err)) return false; note = T("Saved", "Salvato"); return true; }, 16); return; }
        if (a == "freqmenu")
        {
            std::vector<ScItem> v{{T("Everyone", "Tutti"), "", "freq:all"}, {T("People in my rooms", "Chi e' nelle mie stanze"), "", "freq:rooms"}, {T("Nobody", "Nessuno"), "", "freq:nobody"}};
            sc_menu_open(T("Who can ask for your friendship", "Chi puo' chiederti l'amicizia"), std::move(v), feedback);
            return;
        }
        if (a == "blocks")
        {
            std::vector<ScItem> v;
            std::vector<psplay::social::Blocked> bl;
            { std::lock_guard<std::mutex> lk(sc_mx_); bl = sc_blocks_; }
            for (const auto &b : bl) v.push_back({b.name, T("Cross: unblock", "Croce: sblocca"), "unblock:" + b.id});
            if (v.empty()) v.push_back({T("Nobody is blocked", "Nessuno e' bloccato"), "", ""});
            sc_menu_open(T("Blocked users", "Utenti bloccati"), std::move(v), feedback);
            return;
        }
        // the style B flows that still do these (profile photo, cloud backup, rules, sign out, account removal)
        if (a == "photo" || a == "signout" || a == "ms:soc:cloud" || a == "ms:soc:rules" || a == "msr:soc:delete" || a == "rules:ask")
        {
            BpItem it{"", "", a};
            bp_exec(it, feedback);
            return;
        }
    }
    std::vector<ScItem> sc_pending_menu_;     // guarded: a menu a worker prepared (the comments)
    std::string sc_pending_title_;           // guarded

    void sc_kbd_commit(int target, const std::string &text_in, app::Feedback &feedback)
    {
        std::string t = text_in;
        while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back();
        const std::string gid = sc_room_.global ? std::string() : sc_room_.gid;
        if (target == 280 || target == 286)
        {   // a message (an answer when 286)
            if (t.empty() || !sc_room_open_) return;
            const long long reply = target == 286 ? sc_reply_ : 0;
            sc_reply_ = 0;
            sc_msel_ = 0;
            sc_job([gid, t, reply](std::string &, std::string &err) { return psplay::social::message_send(gid, t, reply, std::string(), err); }, 2);
            feedback.play(audio::Cue::select, 0.8f);
            return;
        }
        if (target == 281)
        {   // a new room: the name, then public or private
            if (t.size() < 3) { sc_note(T("The name needs at least 3 characters", "Il nome vuole almeno 3 caratteri")); return; }
            sc_kbd_arg_ = t;
            std::vector<ScItem> v{{T("Private room", "Stanza privata"), T("Who has the code or an invite joins", "Entra chi ha il codice o un invito"), "mkroom2:priv"},
                                  {T("Public room", "Stanza pubblica"), T("Anyone finds it in Discover", "Chiunque la trova in Scopri"), "mkroom2:pub"}};
            sc_menu_open(t, std::move(v), feedback);
            return;
        }
        if (target == 282 && !t.empty())
        {
            sc_job([this, t](std::string &note, std::string &err) {
                std::string g;
                if (!psplay::social::group_join_code(t, err, &g)) return false;
                ScChat c; c.gid = g; c.name = T("Room", "Stanza");
                sc_want_open(c);
                note = T("You joined the room", "Sei entrato nella stanza");
                return true;
            }, 1);
            return;
        }
        if (target == 283) { sc_query_ = t; sc_dsel_ = 0; sc_zone_ = 1; sc_load_disc(); return; }
        if (target == 284) { sc_job([t, this](std::string &note, std::string &err) { if (!psplay::social::set_prefs(&t, nullptr, nullptr, err)) return false; note = T("Status saved", "Stato salvato"); return true; }, 1 | 16); return; }
        if (target == 285) { sc_job([t, this](std::string &note, std::string &err) { if (!psplay::social::set_bio(t, err)) return false; note = T("Bio saved", "Biografia salvata"); return true; }, 16); return; }
        if (target == 287 && t.size() >= 3) { sc_room_.name = t; sc_job([gid, t, this](std::string &note, std::string &err) { if (!psplay::social::room_settings(gid, "\"p_name\":\"" + psplay::social::jesc(t) + "\"", err)) return false; note = T("Room renamed", "Stanza rinominata"); return true; }, 1 | 64); return; }
        if (target == 288) { sc_job([gid, t, this](std::string &note, std::string &err) { if (!psplay::social::room_settings(gid, "\"p_desc\":\"" + psplay::social::jesc(t) + "\"", err)) return false; note = T("Description saved", "Descrizione salvata"); return true; }, 64); return; }
        if (target == 289)
        {
            if (t.empty()) return;
            if (sc_kbd_mode_ == 0)
            {   // a post: then everyone or friends only
                sc_kbd_arg_ = t;
                std::vector<ScItem> v{{T("Everyone", "Tutti"), "", "post2:pub"}, {T("Friends only", "Solo amici"), "", "post2:fr"}};
                sc_menu_open(T("Who reads it?", "Chi lo legge?"), std::move(v), feedback);
            }
            else if (sc_kbd_mode_ == 1)
            {
                const long long id = std::atoll(sc_kbd_arg_.c_str());
                sc_job([id, t, this](std::string &note, std::string &err) { if (!psplay::social::comment_create(id, t, err)) return false; note = T("Comment sent", "Commento inviato"); return true; }, 4);
            }
            else
            {
                sc_job([t, this](std::string &note, std::string &err) {
                    std::string r;
                    if (!psplay::social::friend_request_name(t, r, err)) { return false; }
                    note = r == "friends" ? T("You are friends now", "Ora siete amici") : T("Request sent", "Richiesta inviata");
                    return true;
                }, 1 | 8);
            }
        }
    }

    // ---- sharing: the candidates of a type, read from PS Play's own folders (never config/: it holds the sign-in tokens)
    static const char *sc_share_kinds(int i) { static const char *k[5] = {"save", "cheats", "theme", "screenshot", "settings"}; return k[std::clamp(i, 0, 4)]; }
    static long long sc_dir_bytes(const std::string &dir, int depth = 0)
    {
        long long n = 0;
        DIR *d = ::opendir(dir.c_str());
        if (!d) return 0;
        while (struct dirent *e = ::readdir(d))
        {
            const std::string nm = e->d_name;
            if (nm == "." || nm == "..") continue;
            struct stat st {};
            const std::string full = dir + "/" + nm;
            if (::stat(full.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) { if (depth < 6) n += sc_dir_bytes(full, depth + 1); }
            else n += static_cast<long long>(st.st_size);
        }
        ::closedir(d);
        return n;
    }
    void sc_scan(int kind)
    {
        sc_scanning_ = true;
        std::thread([this, kind] {
            psplay::log::thread_enter("social_c");
            std::vector<ScCand> v;
            auto files_in = [&](const std::string &dir, const std::vector<std::string> &exts, int depth, auto &&self) -> void {
                DIR *d = ::opendir(dir.c_str());
                if (!d) return;
                while (struct dirent *e = ::readdir(d))
                {
                    const std::string nm = e->d_name;
                    if (nm.empty() || nm[0] == '.') continue;
                    const std::string full = dir + "/" + nm;
                    struct stat st {};
                    if (::stat(full.c_str(), &st) != 0) continue;
                    if (S_ISDIR(st.st_mode)) { if (depth > 0) self(full, exts, depth - 1, self); continue; }
                    std::string low = nm;
                    for (char &c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    bool ok = exts.empty();
                    for (const auto &x : exts) ok = ok || (low.size() > x.size() && low.compare(low.size() - x.size(), x.size(), x) == 0);
                    if (!ok || low == "engine.lock") continue;
                    ScCand c;
                    c.label = nm; c.path = full; c.file_name = nm; c.size = static_cast<long long>(st.st_size);
                    char when[32] = {0};
                    std::time_t mt = st.st_mtime;
                    std::strftime(when, sizeof when, "%d/%m/%Y", std::localtime(&mt));
                    c.sub = when;
                    v.push_back(c);
                    if (v.size() >= 60) break;
                }
                ::closedir(d);
            };
            const std::string k = sc_share_kinds(kind);
            if (k == "save")
            {   // the slots exported by the save editor: saves/decrypted/<TITLE>/<slot>
                const std::string root = psplay::dp("/data/ps_play/saves/decrypted");
                if (DIR *d = ::opendir(root.c_str()))
                {
                    while (struct dirent *e = ::readdir(d))
                    {
                        const std::string tid = e->d_name;
                        if (!sc_is_title_id(tid)) continue;
                        if (DIR *d2 = ::opendir((root + "/" + tid).c_str()))
                        {
                            while (struct dirent *e2 = ::readdir(d2))
                            {
                                const std::string slot = e2->d_name;
                                if (slot.empty() || slot[0] == '.') continue;
                                const std::string full = root + "/" + tid + "/" + slot;
                                struct stat st {};
                                if (::stat(full.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
                                ScCand c;
                                c.label = tid + "  \xC2\xB7  " + slot; c.path = full; c.dir = true; c.title_id = tid; c.file_name = slot;
                                c.size = sc_dir_bytes(full);
                                c.sub = T("Exported save (decrypted)", "Salvataggio esportato (decrittato)");
                                v.push_back(c);
                            }
                            ::closedir(d2);
                        }
                    }
                    ::closedir(d);
                }
            }
            else if (k == "cheats")
            {
                files_in(psplay::dp("/data/ps_play/cheats/user"), {}, 1, files_in);
                files_in(psplay::dp("/data/ps_play/cheats"), {".json", ".txt", ".shn", ".mc4", ".xml", ".cht"}, 0, files_in);
            }
            else if (k == "theme")
            {
                const std::string root = psplay::dp("/data/ps_play/themes");
                if (DIR *d = ::opendir(root.c_str()))
                {
                    while (struct dirent *e = ::readdir(d))
                    {
                        const std::string nm = e->d_name;
                        if (nm.empty() || nm[0] == '.') continue;
                        struct stat st {};
                        const std::string full = root + "/" + nm;
                        if (::stat(full.c_str(), &st) != 0) continue;
                        ScCand c;
                        c.label = nm; c.path = full; c.file_name = nm; c.dir = S_ISDIR(st.st_mode);
                        c.size = c.dir ? sc_dir_bytes(full) : static_cast<long long>(st.st_size);
                        c.sub = c.dir ? T("Theme folder", "Cartella del tema") : T("Theme file", "File del tema");
                        v.push_back(c);
                    }
                    ::closedir(d);
                }
            }
            else if (k == "screenshot") files_in("/user/av_contents", {".jpg", ".jpeg", ".png"}, 4, files_in);
            else
            {   // settings: only the safe ones, plus what the user put in /data/ps_play/share
                for (const char *f : {"/data/ps_play/emu_controls.txt", "/data/ps_play/emuview.txt", "/data/ps_play/theme_opts.txt"})
                {
                    struct stat st {};
                    const std::string full = psplay::dp(f);
                    if (::stat(full.c_str(), &st) != 0) continue;
                    ScCand c;
                    c.path = full; c.file_name = full.substr(full.rfind('/') + 1); c.label = c.file_name; c.size = static_cast<long long>(st.st_size);
                    c.sub = T("PS Play setting", "Impostazione di PS Play");
                    v.push_back(c);
                }
                files_in(psplay::dp("/data/ps_play/share"), {}, 1, files_in);
            }
            std::lock_guard<std::mutex> lk(sc_mx_);
            sc_cands_ = std::move(v);
            sc_scanning_ = false;
        }).detach();
    }
    void sc_share_open(app::Feedback &feedback)
    {
        if (!sc_room_open_) return;
        sc_share_ = true;
        sc_share_sel_ = 0;
        { std::lock_guard<std::mutex> lk(sc_mx_); sc_cands_.clear(); }
        sc_scan(sc_share_kind_);
        sc_load_room(8);
        feedback.play(audio::Cue::modal_open, 0.8f);
    }
    int sc_wait_left() const
    {
        std::lock_guard<std::mutex> lk(sc_mx_);
        if (sc_allow_.wait_s <= 0) return 0;
        return std::max(0, static_cast<int>(std::ceil(sc_allow_.wait_s - (sc_now() - sc_allow_at_))));
    }
    void sc_share_go(app::Feedback &feedback)
    {
        ScCand c;
        psplay::social::Allowance al;
        {
            std::lock_guard<std::mutex> lk(sc_mx_);
            if (sc_share_sel_ < 0 || sc_share_sel_ >= static_cast<int>(sc_cands_.size())) return;
            c = sc_cands_[static_cast<std::size_t>(sc_share_sel_)];
            al = sc_allow_;
        }
        const int wait = sc_wait_left();
        if (wait > 0) { sc_note(sc_err("cooldown:" + std::to_string(wait))); feedback.play(audio::Cue::error, 0.8f); return; }
        if (!al.can && !al.reason.empty()) { sc_note(sc_err(al.reason)); feedback.play(audio::Cue::error, 0.8f); return; }
        if (sc_sharing_.exchange(true)) return;
        const std::string gid = sc_room_.global ? std::string() : sc_room_.gid, kind = sc_share_kinds(sc_share_kind_);
        const long long maxf = al.max_file > 0 ? al.max_file : (4 << 20);
        sc_note(T("Compressing and sending...", "Compressione e invio..."));
        std::thread([this, c, gid, kind, maxf] {
            psplay::log::thread_enter("social_c");
            namespace S = psplay::social;
            std::string err, blob;
            std::vector<std::pair<std::string, std::string>> files;
            std::size_t total = 0;
            bool ok = true;
            if (c.dir) ok = S::collect_dir(c.path, "", files, total, err);
            else
            {
                std::string data;
                ok = S::read_whole(c.path, data, 32u << 20);
                if (ok) files.emplace_back(c.file_name, std::move(data)); else err = T("the file can't be read", "il file non si legge");
            }
            if (ok && files.empty()) { ok = false; err = T("nothing to send", "niente da inviare"); }
            if (ok && !S::pack_files(files, blob)) { ok = false; err = T("compression failed", "compressione fallita"); }
            if (ok && static_cast<long long>(blob.size()) > maxf) { ok = false; err = "too_big:" + std::to_string(maxf); }
            std::string sid;
            bool existing = false;
            const std::string title = c.dir && !c.title_id.empty() ? c.title_id + " " + c.file_name : c.file_name;
            if (ok) ok = S::share_put(gid, kind, title, "", c.title_id, c.file_name, blob, sid, existing, err);
            if (ok)
            {   // the file card goes in the chat too, so the room sees it
                std::string e2;
                S::message_send(gid, std::string(T("Shared: ", "Condiviso: ")) + title, 0, sid, e2);
                sc_note(existing ? std::string(T("Already in this room: nothing uploaded", "Gia' in questa stanza: niente caricato")) : std::string(T("Shared", "Condiviso")) + " (" + sc_size(static_cast<long long>(blob.size())) + ")");
            }
            else sc_note(sc_err(err));
            sc_sharing_ = false;
            sc_reload_room_ = true;
        }).detach();
        sc_share_ = false;
        feedback.play(audio::Cue::select, 0.8f);
    }
    // download + put it where PS Play uses it
    void sc_download(const std::string &id)
    {
        sc_note(T("Downloading...", "Download..."));
        std::thread([this, id] {
            psplay::log::thread_enter("social_c");
            namespace S = psplay::social;
            std::string blob, err;
            S::RFile meta;
            if (!S::share_get(id, blob, meta, err)) { sc_note(sc_err(err)); return; }
            std::vector<std::pair<std::string, std::string>> files;
            if (!S::unpack_files(blob, files, err)) { sc_note(err); return; }
            std::string dest;
            if (meta.kind == "save" && sc_is_title_id(meta.title_id) && S::safe_rel(meta.file_name))
            {   // next to the save editor's exports: the game's Saves menu imports it (re-encrypted for this console)
                dest = psplay::dp("/data/ps_play/saves/decrypted") + std::string("/") + meta.title_id + "/" + meta.file_name;
                struct stat st {};
                if (::stat(dest.c_str(), &st) == 0) std::rename(dest.c_str(), (dest + ".old-" + std::to_string(static_cast<long long>(std::time(nullptr)))).c_str());
            }
            else if (meta.kind == "cheats") dest = psplay::dp("/data/ps_play/cheats/user");
            else if (meta.kind == "theme") dest = psplay::dp("/data/ps_play/themes");
            else dest = psplay::dp("/data/ps_play/social/downloads");
            int n = 0;
            for (const auto &f : files)
            {
                const std::string full = dest + "/" + f.first;
                sc_mkdirs(full.substr(0, full.rfind('/')));
                if (FILE *o = std::fopen((full + ".part").c_str(), "wb"))
                {
                    const bool w = std::fwrite(f.second.data(), 1, f.second.size(), o) == f.second.size();
                    std::fclose(o);
                    if (w && std::rename((full + ".part").c_str(), full.c_str()) == 0) ++n;
                }
            }
            if (n == static_cast<int>(files.size()))
                sc_note(meta.kind == "save" ? std::string(T("Save ready: import it from the game's Saves menu", "Salvataggio pronto: importalo dal menu Salvataggi del gioco"))
                                            : std::string(T("Saved in ", "Salvato in ")) + dest);
            else sc_note(T("Some files could not be written", "Alcuni file non si sono scritti"));
            sc_reload_room_ = true;
        }).detach();
    }

    // ================= drawing (1920x1080) =================
    const ui::FontRef &sc_tf() const { return context_.fonts.title.font ? context_.fonts.title : context_.fonts.display; }   // Bebas Neue
    float sc_w(const ui::FontRef &f, const std::string &t, float size) const { return f.measure(t, ui::scaled_size(size)); }
    void sc_btn(gfx::DrawList &list, ui::Button b, float x, float cy, float size) const { ui::draw_button(list, context_.fonts, ui::GlyphStyle::dark(), b, x, cy, size); }
    void sc_focus(gfx::DrawList &list, const Rect &r, float radius) const
    {
        list.glow(r, radius, 18, sc_col(0x12c2a3, 0.25f));
        list.bordered_rect(r.inset(-3), radius + 3, Color::rgb(0x000000, 0.0f), 4.0f, kWhite);
    }
    void sc_panel(gfx::DrawList &list, const Rect &r, float radius = 26.0f, float a = 0.05f) const
    {
        list.rounded_rect(r, radius, kWhite.with_alpha(a));
        list.bordered_rect(r, radius, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.07f));
    }
    void sc_tile(gfx::DrawList &list, const Rect &r, const std::string &name, const std::string &seed, float radius) const
    {
        const Color c = bp_hue(seed.empty() ? name : seed);
        list.gradient_rect_h(r, radius, c, gfx::mix(c, sc_col(0x12c2a3), 0.45f));
        ui::text(list, context_.fonts.semibold, bp_initials(name), r.cx(), r.cy() + r.h * 0.13f, r.h * 0.36f, kWhite, gfx::Align::center);
    }
    void sc_kind_tile(gfx::DrawList &list, const Rect &r, const std::string &kind) const
    {
        list.rounded_rect(r, 16, sc_kind_col(kind));
        ui::text(list, sc_tf(), sc_kind_tag(kind), r.cx(), r.cy() + r.h * 0.17f, r.h * 0.46f, kWhite, gfx::Align::center, 1.0f);
    }
    void sc_bar(gfx::DrawList &list, float x, float y, float w, double frac, bool warn) const
    {
        list.rounded_rect({x, y, w, 14}, 7, kWhite.with_alpha(0.10f));
        const float fw = static_cast<float>(std::clamp(frac, 0.0, 1.0)) * w;
        if (fw > 1.0f) list.gradient_rect_h({x, y, std::max(14.0f, fw), 14}, 7, warn ? sc_col(0xffc14d) : sc_col(0x12c2a3), warn ? sc_col(0xff8a4d) : sc_col(0x4f7cff));
    }
    float sc_chip(gfx::DrawList &list, float x, float y, const std::string &t, bool on, float h = 48.0f, float size = 21.0f) const
    {   // a pill label; returns its width
        const ui::FontRef &f = on ? context_.fonts.semibold : context_.fonts.regular;
        const float w = sc_w(f, t, size) + 44;
        list.rounded_rect({x, y, w, h}, h / 2, on ? sc_col(0x12c2a3) : kWhite.with_alpha(0.06f));
        ui::text(list, f, t, x + w / 2, y + h / 2 + size * 0.36f, size, on ? sc_col(0x03241d) : kWhite.with_alpha(0.72f), gfx::Align::center);
        return w;
    }
    void sc_react_icon(gfx::DrawList &list, const std::string &k, float cx, float cy, float s) const
    {
        if (k == "heart")
        {
            const Color c = sc_col(0xff6fae);
            list.circle(cx - s * 0.25f, cy - s * 0.12f, s * 0.29f, c);
            list.circle(cx + s * 0.25f, cy - s * 0.12f, s * 0.29f, c);
            const float t[6] = {cx - s * 0.52f, cy - s * 0.02f, cx + s * 0.52f, cy - s * 0.02f, cx, cy + s * 0.52f};
            list.polygon(t, 3, c);
        }
        else if (k == "star")
        {
            float p[20];
            for (int i = 0; i < 10; ++i)
            {
                const float ang = -1.5708f + i * 0.6283f, rr = (i % 2 ? 0.24f : 0.55f) * s;
                p[i * 2] = cx + std::cos(ang) * rr; p[i * 2 + 1] = cy + std::sin(ang) * rr;
            }
            for (int i = 0; i < 10; i += 2)
            {   // five triangles from the centre: a convex fill per point
                const float t[6] = {cx, cy, p[i * 2], p[i * 2 + 1], p[((i + 1) % 10) * 2], p[((i + 1) % 10) * 2 + 1]};
                const float t2[6] = {cx, cy, p[((i + 9) % 10) * 2], p[((i + 9) % 10) * 2 + 1], p[i * 2], p[i * 2 + 1]};
                list.polygon(t, 3, sc_col(0xffc14d));
                list.polygon(t2, 3, sc_col(0xffc14d));
            }
        }
        else if (k == "up")
        {
            const Color c = sc_col(0x12c2a3);
            const float t[6] = {cx, cy - s * 0.5f, cx + s * 0.45f, cy, cx - s * 0.45f, cy};
            list.polygon(t, 3, c);
            list.rounded_rect({cx - s * 0.16f, cy - 1, s * 0.32f, s * 0.48f}, 2, c);
        }
        else
        {   // laugh: a face
            list.circle(cx, cy, s * 0.48f, sc_col(0xffc14d));
            list.circle(cx - s * 0.17f, cy - s * 0.12f, s * 0.07f, sc_col(0x3a2a00));
            list.circle(cx + s * 0.17f, cy - s * 0.12f, s * 0.07f, sc_col(0x3a2a00));
            list.line(cx - s * 0.24f, cy + s * 0.10f, cx, cy + s * 0.26f, 3.0f, sc_col(0x3a2a00));
            list.line(cx, cy + s * 0.26f, cx + s * 0.24f, cy + s * 0.10f, 3.0f, sc_col(0x3a2a00));
        }
    }
    void sc_backdrop(gfx::DrawList &list) const
    {
        list.rounded_rect({0, 0, 1920, 1080}, 0, sc_col(0x05121a));
        list.glow({610, -420, 700, 420}, 210, 430, sc_col(0x12c2a3, 0.20f));
        list.glow({1540, 820, 420, 360}, 180, 420, sc_col(0x6b5bd6, 0.24f));
    }
    void sc_topbar(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        const float w = ui::text(list, f.semibold, "PS Play", 96, 90, 30, kWhite);
        ui::text(list, f.regular, "Social", 96 + w + 9, 90, 30, kWhite.with_alpha(0.7f));
        int nnot = 0, nreq = 0, online = 0;
        {
            std::lock_guard<std::mutex> lk(sc_mx_);
            const auto a = sc_unread_.find("notifications"); if (a != sc_unread_.end()) nnot = a->second;
            const auto b = sc_unread_.find("requests"); if (b != sc_unread_.end()) nreq = b->second;
            for (const auto &x : sc_lobby_) online += x.online ? 1 : 0;
        }
        const char *names[kScCount] = {"Lobby", T("Rooms", "Stanze"), T("News", "Novita'"), T("Friends", "Amici"), T("Profile", "Profilo")};
        const int badge[kScCount] = {0, 0, nnot, nreq, 0};
        float x = 96 + w + 9 + sc_w(f.regular, "Social", 30) + 40;
        float tw = 12;
        for (int i = 0; i < kScCount; ++i) tw += sc_w(i == sc_sec_ ? f.semibold : f.regular, names[i], 22) + 48 + (badge[i] ? 40 : 0);
        list.rounded_rect({x, 44, tw, 60}, 30, kWhite.with_alpha(0.06f));
        x += 6;
        for (int i = 0; i < kScCount; ++i)
        {
            const bool on = i == sc_sec_;
            const ui::FontRef &ff = on ? f.semibold : f.regular;
            const float pw = sc_w(ff, names[i], 22) + 48 + (badge[i] ? 40 : 0);
            if (on) list.rounded_rect({x, 50, pw, 48}, 24, sc_col(0x12c2a3));
            ui::text(list, ff, names[i], x + 24, 82, 22, on ? sc_col(0x03241d) : kWhite.with_alpha(0.68f));
            if (badge[i])
            {
                const std::string n = badge[i] > 9 ? "9+" : std::to_string(badge[i]);
                const float bx = x + pw - 50;
                list.rounded_rect({bx, 62, 30, 24}, 12, sc_col(0x6b5bd6));
                ui::text(list, f.semibold, n, bx + 15, 80, 16, kWhite, gfx::Align::center);
            }
            x += pw;
        }
        const std::string me = psplay::social::username();
        std::string av;
        { std::lock_guard<std::mutex> lk(sc_mx_); av = sc_avatar_; }
        const std::string on_t = std::to_string(online) + (online == 1 ? T(" friend online", " amico online") : T(" friends online", " amici online"));
        ui::text(list, f.regular, on_t, 1748, 84, 22, kWhite.with_alpha(0.8f), gfx::Align::right);
        bp_avatar(list, 1797, 76, 27, me, av, true);
    }
    // Bebas Neue (the headlines) carries ASCII and a few marks only: no accented letters, no ellipsis - the font would draw
    // the bare letter (accent lost) or "?". Every headline goes through here: upper case (Latin-1 too), an accented capital
    // drawn as its letter + a drawn accent, anything else Bebas lacks in Montserrat, too long -> "..." (Bebas has the dot).
    // Left aligned; returns the width drawn.
    float sc_title(gfx::DrawList &list, const std::string &text, float x, float y, float size, Color col, float max_w = 1e9f, float tracking = 1.0f) const
    {
        const ui::FontRef &bf = sc_tf();
        const ui::FontRef &fb = context_.fonts.display;
        struct Piece { std::string s; bool fallback = false; int mark = 0; float w = 0; };
        auto enc = [](std::uint32_t cp) {
            std::string o;
            if (cp < 0x80) o += static_cast<char>(cp);
            else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 63)); }
            else if (cp < 0x10000) { o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 63)); o += static_cast<char>(0x80 | (cp & 63)); }
            else { o += static_cast<char>(0xF0 | (cp >> 18)); o += static_cast<char>(0x80 | ((cp >> 12) & 63)); o += static_cast<char>(0x80 | ((cp >> 6) & 63)); o += static_cast<char>(0x80 | (cp & 63)); }
            return o;
        };
        // 0xC0..0xDD: the base letter and the accent (1 grave, 2 acute, 3 circumflex, 4 tilde, 5 diaeresis, 6 ring; '?' = no split)
        static const char kBase[] = "AAAAAA?CEEEEIIII?NOOOOO??UUUUY";
        static const int kMark[30] = {1, 2, 3, 4, 5, 6, 0, 0, 1, 2, 3, 5, 1, 2, 3, 5, 0, 4, 1, 2, 3, 4, 5, 0, 0, 1, 2, 3, 5, 2};
        const bool can = bf.font != nullptr;
        std::vector<Piece> ps;
        for (std::size_t i = 0; i < text.size();)
        {
            const unsigned char c0 = static_cast<unsigned char>(text[i]);
            std::uint32_t cp = c0;
            int n = 1;
            if (c0 >= 0xF0) { cp = c0 & 7u; n = 4; } else if (c0 >= 0xE0) { cp = c0 & 15u; n = 3; } else if (c0 >= 0xC0) { cp = c0 & 31u; n = 2; }
            for (int k = 1; k < n && i + k < text.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 63u);
            i += static_cast<std::size_t>(n);
            if (cp >= 'a' && cp <= 'z') cp -= 32;
            else if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) cp -= 0x20;   // a with an accent -> its capital
            Piece pc;
            if (can && bf.font->has_glyph(cp)) pc.s = enc(cp);
            else if (cp == 0x2026) pc.s = "...";
            else if (can && cp >= 0xC0 && cp <= 0xDD && kBase[cp - 0xC0] != '?' && bf.font->has_glyph(static_cast<unsigned char>(kBase[cp - 0xC0])))
            {
                pc.s = std::string(1, kBase[cp - 0xC0]);
                pc.mark = kMark[cp - 0xC0];
            }
            else { pc.s = enc(cp); pc.fallback = true; }
            pc.w = (pc.fallback ? fb : bf).measure(pc.s, ui::scaled_size(pc.fallback ? size * 0.82f : size));
            ps.push_back(pc);
        }
        float total = 0;
        for (const auto &pc : ps) total += pc.w + tracking;
        if (total > max_w)
        {   // drop from the end until "..." fits
            const float dots = bf.measure("...", ui::scaled_size(size)) + 3 * tracking;
            while (!ps.empty() && total + dots > max_w) { total -= ps.back().w + tracking; ps.pop_back(); }
            while (!ps.empty() && ps.back().s == " ") { total -= ps.back().w + tracking; ps.pop_back(); }
            Piece d; d.s = "..."; d.w = dots - 3 * tracking;
            ps.push_back(d);
        }
        // draw: each run of Bebas letters in ONE call (accented ones as their bare letter, so the font kerns the whole word),
        // then every accent over its letter, placed with the same measures; what Bebas lacks in Montserrat
        float px = x;
        for (std::size_t i = 0; i < ps.size();)
        {
            if (ps[i].fallback) { px += ui::text(list, fb, ps[i].s, px, y, size * 0.82f, col) + tracking; ++i; continue; }
            std::string run;
            std::vector<std::pair<std::size_t, int>> marks;   // byte offset of the letter in the run, its accent
            std::size_t j = i;
            while (j < ps.size() && !ps[j].fallback) { if (ps[j].mark) marks.push_back({run.size(), ps[j].mark}); run += ps[j].s; ++j; }
            const float rw = ui::text(list, bf, run, px, y, size, col, gfx::Align::left, tracking);
            for (const auto &m : marks)
            {
                const std::string pre = run.substr(0, m.first), ch = run.substr(m.first, 1);   // the bare letter is ASCII
                const float cw = bf.measure(ch, ui::scaled_size(size));
                const float lx = px + bf.measure(pre + ch, ui::scaled_size(size), tracking) - cw;
                const float lw = std::max(2.0f, size * 0.07f);
                auto L = [&](float ax, float ay, float bx, float by) { list.line(lx + cw * ax, y - size * ay, lx + cw * bx, y - size * by, lw, col); };
                if (m.second == 1) L(0.30f, 0.89f, 0.58f, 0.77f);
                else if (m.second == 2) L(0.42f, 0.77f, 0.70f, 0.89f);
                else if (m.second == 3) { L(0.24f, 0.77f, 0.50f, 0.89f); L(0.50f, 0.89f, 0.76f, 0.77f); }
                else if (m.second == 4) { L(0.20f, 0.81f, 0.40f, 0.88f); L(0.40f, 0.88f, 0.60f, 0.81f); L(0.60f, 0.81f, 0.80f, 0.88f); }
                else if (m.second == 5) { list.circle(lx + cw * 0.32f, y - size * 0.83f, size * 0.05f, col); list.circle(lx + cw * 0.68f, y - size * 0.83f, size * 0.05f, col); }
                else if (m.second == 6) list.circle(lx + cw * 0.5f, y - size * 0.84f, size * 0.06f, col);
            }
            px += rw + tracking;
            i = j;
        }
        return px - x;
    }
    float sc_bigtitle(gfx::DrawList &list, const std::string &t, float y, float size = 96.0f) const
    {
        return sc_title(list, t, 96, y, size, kWhite, 1500);
    }
    // a room / chat card (Lobby and Rooms)
    void sc_room_card(gfx::DrawList &list, const Rect &r, const ScChat &c, bool foc) const
    {
        if (foc) list.push_transform(1.05f, r.cx(), r.cy(), 0, 0);
        sc_panel(list, r);
        const Color hue = c.global ? sc_col(0x4f7cff) : bp_hue(c.dm ? c.dm_uid : c.gid);
        list.push_clip(r);
        list.gradient_rect({r.x, r.y, 8, r.h}, 0, hue, gfx::mix(hue, sc_col(0x12c2a3), 0.5f));
        list.pop_clip();
        sc_title(list, c.name, r.x + 26, r.y + 66, 46, kWhite, r.w - 52);
        std::string sub = c.global ? std::string(T("Global chat", "Chat globale")) : c.dm ? std::string(T("Private chat", "Chat privata"))
                        : c.priv ? std::string(T("Private room", "Stanza privata")) : std::string(T("Public room", "Stanza pubblica"));
        if (c.unread > 0) sub += "  \xC2\xB7  " + std::to_string(c.unread) + T(" new", " nuovi");
        if (c.muted) sub += std::string("  \xC2\xB7  ") + T("muted", "silenziata");   // b100
        ui::text(list, context_.fonts.regular, bp_fit(context_.fonts.regular, sub, 19, r.w - 52), r.x + 26, r.y + 98, 19, c.unread > 0 ? sc_col(0x7fe6d3) : kWhite.with_alpha(0.62f));
        if (c.dm) bp_avatar(list, r.x + 50, r.y + r.h - 46, 24, c.name, c.avatar_v > 0 ? psplay::social::avatar_url(c.dm_uid, c.avatar_v) : std::string(), c.online > 0);
        else if (!c.faces.empty())
        {
            std::vector<std::string> fs;
            std::size_t p = 0;
            while (p <= c.faces.size() && fs.size() < 3) { const std::size_t e = c.faces.find(',', p); fs.push_back(c.faces.substr(p, e == std::string::npos ? std::string::npos : e - p)); if (e == std::string::npos) break; p = e + 1; }
            for (std::size_t i = 0; i < fs.size(); ++i)
            {
                list.circle(r.x + 48 + i * 30.0f, r.y + r.h - 44, 24, sc_col(0x0b1c24));
                bp_avatar(list, r.x + 48 + i * 30.0f, r.y + r.h - 44, 21, fs[i], std::string(), false);
            }
        }
        if (!c.dm && (c.online > 0 || c.global))
        {
            const std::string n = std::to_string(c.online);
            const float nw = sc_w(context_.fonts.semibold, n, 19);
            list.circle(r.x + r.w - 30 - nw - 14, r.y + r.h - 50, 6, sc_col(0x3ddc84));
            ui::text(list, context_.fonts.semibold, n, r.x + r.w - 26, r.y + r.h - 43, 19, sc_col(0x7ee8a1), gfx::Align::right);
        }
        if (foc) { sc_focus(list, r, 26); list.pop_transform(); }
    }
    void sc_action_card(gfx::DrawList &list, const Rect &r, const std::string &title, const std::string &sub, bool foc) const
    {
        if (foc) list.push_transform(1.05f, r.cx(), r.cy(), 0, 0);
        list.rounded_rect(r, 26, kWhite.with_alpha(0.03f));
        list.bordered_rect(r, 26, Color::rgb(0x000000, 0.0f), 2.0f, kWhite.with_alpha(0.18f));
        ui::text(list, context_.fonts.regular, "+", r.x + 30, r.y + 80, 60, sc_col(0x7fe6d3));
        ui::text(list, context_.fonts.semibold, bp_fit(context_.fonts.semibold, title, 24, r.w - 52), r.x + 26, r.y + r.h - 62, 24, kWhite);
        ui::text(list, context_.fonts.regular, bp_fit(context_.fonts.regular, sub, 18, r.w - 52), r.x + 26, r.y + r.h - 30, 18, kWhite.with_alpha(0.55f));
        if (foc) { sc_focus(list, r, 26); list.pop_transform(); }
    }

    void sc_draw_lobby(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        std::vector<psplay::social::LobbyFriend> lob;
        std::vector<ScChat> chats;
        bool old = false, loaded = false;
        { std::lock_guard<std::mutex> lk(sc_mx_); lob = sc_lobby_; chats = sc_chats_; old = sc_srv_old_; loaded = sc_loaded_c_; }
        int online = 0;
        for (const auto &x : lob) online += x.online ? 1 : 0;
        sc_bigtitle(list, T("WHO'S HERE NOW", "CHI C'\xC3\x88 ADESSO"), 232);
        std::string lead = !loaded ? std::string(T("Loading...", "Caricamento..."))
                         : lob.empty() ? std::string(T("No friends yet: find them in Friends (L1/R1)", "Ancora nessun amico: trovali nella scheda Amici (L1/R1)"))
                         : online == 0 ? std::string(T("No friend online right now", "Nessun amico online in questo momento"))
                         : std::to_string(online) + (online == 1 ? T(" friend online. Write to them or join their room.", " amico online. Scrivigli o raggiungilo nella sua stanza.")
                                                                 : T(" friends online. Write to them or join their rooms.", " amici online. Scrivigli o raggiungili nelle loro stanze."));
        ui::text(list, f.regular, lead, 100, 282, 25, kWhite.with_alpha(0.7f));
        if (old)
        {
            const Rect b{1000, 150, 824, 110};
            list.rounded_rect(b, 22, sc_col(0xffc14d, 0.14f));
            ui::paragraph(list, f.semibold, T("The Social server needs its update: run docs/social/supabase_social_c.sql in Supabase's SQL Editor.",
                                              "Il server Social va aggiornato: esegui docs/social/supabase_social_c.sql nel SQL Editor di Supabase."),
                          b.x + 24, b.y + 42, 21, b.w - 48, 30, sc_col(0xffd88a), 3);
        }
        // the friends: big tokens, online first
        const int n = static_cast<int>(lob.size());
        const int off = std::max(0, std::min(sc_fsel_ - 6, n - 7));
        for (int i = off; i < n && i < off + 7; ++i)
        {
            const auto &p = lob[static_cast<std::size_t>(i)];
            const float cx = 96 + 105 + (i - off) * 253.0f, cy = 409;
            const bool foc = sc_zone_ == 0 && i == sc_fsel_;
            if (foc)
            {
                list.push_transform(1.12f, cx, cy, 0, 0);
                list.glow({cx - 90, cy - 90, 180, 180}, 90, 60, sc_col(0x12c2a3, 0.45f));
                list.circle(cx, cy, 96, kWhite);
            }
            list.circle(cx, cy, 89, p.online ? gfx::mix(sc_col(0x12c2a3), sc_col(0x6b5bd6), 0.45f) : kWhite.with_alpha(0.18f));
            list.circle(cx, cy, 83, sc_col(0x05121a));
            bp_avatar(list, cx, cy, 77, p.name, p.avatar_v > 0 ? psplay::social::avatar_url(p.id, p.avatar_v) : std::string(), false);
            if (!p.online) list.circle(cx, cy, 77, sc_col(0x05121a, 0.5f));
            if (foc) list.pop_transform();
            const float ny = cy + (foc ? 134.0f : 122.0f);
            ui::text(list, f.semibold, bp_fit(f.semibold, p.name, 24, 230), cx, ny, 24, p.online ? kWhite : kWhite.with_alpha(0.55f), gfx::Align::center);
            const std::string act = !p.online ? std::string("offline") : !p.activity.empty() ? p.activity : !p.status.empty() ? p.status : std::string("online");
            ui::text(list, f.regular, bp_fit(f.regular, act, 19, 236), cx, ny + 30, 19, p.online ? sc_col(0x7fe6d3) : kWhite.with_alpha(0.45f), gfx::Align::center);
            if (foc)
            {   // what Cross does, and that Options has the rest
                const float cw = sc_w(f.semibold, T("Message", "Messaggio"), 19) + 70, ow = sc_w(f.semibold, T("More", "Altro"), 19) + 70;
                float bx = cx - (cw + ow + 10) / 2;
                list.rounded_rect({bx, ny + 46, cw, 46}, 23, kWhite);
                sc_btn(list, ui::Button::cross, bx + 12, ny + 69, 26);
                ui::text(list, f.semibold, T("Message", "Messaggio"), bx + 46, ny + 76, 19, sc_col(0x05121a));
                bx += cw + 10;
                list.rounded_rect({bx, ny + 46, ow, 46}, 23, kWhite.with_alpha(0.12f));
                sc_btn(list, ui::Button::options, bx + 12, ny + 69, 26);
                ui::text(list, f.semibold, T("More", "Altro"), bx + 52, ny + 76, 19, kWhite);
            }
        }
        if (n > off + 7)
        {   // more friends to the right: a drawn chevron (no font of the app has the glyph)
            list.line(1838, 384, 1860, 409, 5.0f, kWhite.with_alpha(0.5f));
            list.line(1860, 409, 1838, 434, 5.0f, kWhite.with_alpha(0.5f));
        }
        // rooms and chats
        ui::text(list, f.semibold, T("Rooms and chats", "Stanze e chat"), 96, 702, 25, kWhite);
        const int m = static_cast<int>(chats.size());
        const int roff = std::max(0, std::min(sc_lrsel_ - 3, m - 4));
        const float cw = (1728.0f - 3 * 24) / 4;
        for (int i = roff; i < m && i < roff + 4; ++i)
            sc_room_card(list, {96 + (i - roff) * (cw + 24), 726, cw, 210}, chats[static_cast<std::size_t>(i)], sc_zone_ == 1 && i == sc_lrsel_);
    }

    void sc_draw_rooms(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        std::vector<ScChat> mine;
        std::vector<psplay::social::Room> disc;
        {
            std::lock_guard<std::mutex> lk(sc_mx_);
            for (const auto &c : sc_chats_) if (!c.global && !c.dm) mine.push_back(c);
            disc = sc_disc_;
        }
        sc_bigtitle(list, T("ROOMS", "STANZE"), 232);
        ui::text(list, f.regular, std::string(T("Your ", "Le tue ")) + std::to_string(mine.size()) + T(" rooms and the ones open to everyone.", " stanze e quelle aperte a tutti."), 100, 282, 25, kWhite.with_alpha(0.7f));
        float x = 96;
        for (const char *c : {"", "help", "retro", "homebrew", "film", "music", "other"}) x += sc_chip(list, x, 306, sc_cat_name(c), sc_cat_ == c) + 10;
        {
            const std::string s = sc_query_.empty() ? std::string(T("Search a room", "Cerca una stanza")) : std::string(T("Search: ", "Cerca: ")) + sc_query_;
            const Rect sr{1404, 306, 420, 48};
            list.rounded_rect(sr, 24, kWhite.with_alpha(0.06f));
            sc_btn(list, ui::Button::triangle, sr.x + 12, sr.cy(), 28);
            ui::text(list, f.regular, bp_fit(f.regular, s, 21, 340), sr.x + 52, sr.y + 32, 21, kWhite.with_alpha(sc_query_.empty() ? 0.45f : 0.9f));
        }
        const int n = static_cast<int>(mine.size()) + 2;   // + "Create" + "Join with a code"
        const int off = std::max(0, std::min(sc_mysel_ - 3, n - 4));
        const float cw = (1728.0f - 3 * 24) / 4;
        for (int i = off; i < n && i < off + 4; ++i)
        {
            const Rect r{96 + (i - off) * (cw + 24), 390, cw, 210};
            const bool foc = sc_zone_ == 0 && i == sc_mysel_;
            if (i < static_cast<int>(mine.size())) sc_room_card(list, r, mine[static_cast<std::size_t>(i)], foc);
            else if (i == static_cast<int>(mine.size())) sc_action_card(list, r, T("Create a room", "Crea una stanza"), T("Private or public, you decide", "Privata o pubblica, decidi tu"), foc);
            else sc_action_card(list, r, T("Join with a code", "Entra con un codice"), T("The code a friend gave you", "Il codice che ti ha dato un amico"), foc);
        }
        ui::text(list, f.semibold, T("Discover", "Scopri"), 96, 656, 25, kWhite);
        if (disc.empty())
            ui::text(list, f.regular, sc_busy_misc_.load() ? T("Loading...", "Caricamento...") : T("No public room here: make one!", "Nessuna stanza pubblica qui: creane una!"), 96, 712, 22, kWhite.with_alpha(0.5f));
        const int dn = static_cast<int>(disc.size());
        const int row = sc_dsel_ / 3, first = std::max(0, row - 1) * 3;
        const float dw = (1728.0f - 2 * 18) / 3;
        for (int i = first; i < dn && i < first + 6; ++i)
        {
            const auto &d = disc[static_cast<std::size_t>(i)];
            const Rect r{96 + (i % 3) * (dw + 18), 676 + ((i - first) / 3) * 138.0f, dw, 120};
            const bool foc = sc_zone_ == 1 && i == sc_dsel_;
            sc_panel(list, r, 24, foc ? 0.08f : 0.04f);
            sc_tile(list, {r.x + 22, r.y + 25, 70, 70}, d.name, d.id, 20);
            ui::text(list, f.semibold, bp_fit(f.semibold, d.name, 23, dw - 260), r.x + 112, r.y + 42, 23, kWhite);
            ui::text(list, f.regular, bp_fit(f.regular, d.desc.empty() ? sc_cat_name(d.category) : d.desc, 17, dw - 260), r.x + 112, r.y + 70, 17, kWhite.with_alpha(0.55f));
            ui::text(list, f.regular, std::to_string(d.members) + T(" members  \xC2\xB7  ", " membri  \xC2\xB7  ") + std::to_string(d.online) + " online", r.x + 112, r.y + 96, 17, kWhite.with_alpha(0.55f));
            const std::string jt = d.member ? T("You're in", "Ci sei") : T("Join", "Entra");
            const float jw = sc_w(f.semibold, jt, 18) + 36;
            list.rounded_rect({r.x + r.w - jw - 20, r.y + 38, jw, 44}, 22, d.member ? sc_col(0x12c2a3, 0.25f) : kWhite.with_alpha(0.1f));
            ui::text(list, f.semibold, jt, r.x + r.w - 20 - jw / 2, r.y + 67, 18, d.member ? sc_col(0x7fe6d3) : kWhite, gfx::Align::center);
            if (foc) sc_focus(list, r, 24);
        }
    }

    // ---- the open room
    void sc_room_head(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        psplay::social::RoomInfo info;
        std::vector<psplay::social::Member> mem;
        int nfiles = 0;
        { std::lock_guard<std::mutex> lk(sc_mx_); info = sc_info_; mem = sc_members_; nfiles = static_cast<int>(sc_files_.size()); }
        const float tw = sc_bigtitle(list, sc_room_.name, 232);
        std::string sub, on;
        if (sc_room_.global) { sub = std::string(T("Global chat  \xC2\xB7  ", "Chat globale  \xC2\xB7  ")) + std::to_string(sc_room_.members) + T(" users  \xC2\xB7  ", " utenti  \xC2\xB7  "); on = std::to_string(sc_room_.online) + " online"; }
        else if (sc_room_.dm) sub = T("Private chat: only the two of you read it", "Chat privata: la leggete solo voi due");
        else
        {
            const int members = info.members ? info.members : sc_room_.members, online = info.members ? info.online : sc_room_.online;
            sub = std::string(info.priv || sc_room_.priv ? T("Private room", "Stanza privata") : T("Public room", "Stanza pubblica")) + "  \xC2\xB7  " + std::to_string(members) + T(" members  \xC2\xB7  ", " membri  \xC2\xB7  ");
            on = std::to_string(online) + T(" here now", " qui ora");
        }
        if (sc_room_.mod) sub = std::string(T("Moderation view: read only, no trace  \xC2\xB7  ", "Vista di moderazione: sola lettura, nessuna traccia  \xC2\xB7  ")) + sub;   // b100
        const float sx = 96 + std::min(tw, 1100.0f) + 28;
        const float sw = ui::text(list, f.regular, sub, sx, 226, 23, sc_room_.mod ? sc_col(0xffc46b) : kWhite.with_alpha(0.7f));
        if (!on.empty()) ui::text(list, f.semibold, on, sx + sw, 226, 23, sc_col(0x7ee8a1));
        // the tabs (L1/R1)
        const int ntabs = sc_room_.global || sc_room_.dm ? 2 : 4;
        float x = 96;
        for (int i = 0; i < ntabs; ++i)
        {
            std::string t = i == kScChat ? "Chat" : i == kScFiles ? T("Files", "File") : i == kScMembers ? T("Members", "Membri") : "Info";
            if (i == kScFiles && nfiles) t += "  " + std::to_string(nfiles);
            if (i == kScMembers && info.members) t += "  " + std::to_string(info.members);
            const bool sel = i == sc_tab_;
            const float w = sc_w(sel ? f.semibold : f.regular, t, 22) + 48;
            list.rounded_rect({x, 262, w, 50}, 25, sel ? kWhite : kWhite.with_alpha(0.05f));
            ui::text(list, sel ? f.semibold : f.regular, t, x + 24, 295, 22, sel ? sc_col(0x05121a) : kWhite.with_alpha(0.72f));
            x += w + 10;
        }
        // who is here
        float fx = 1824;
        const std::string here = std::to_string(sc_room_.global ? sc_room_.online : std::count_if(mem.begin(), mem.end(), [](const psplay::social::Member &m) { return m.online; })) + T(" in the room", " in stanza");
        fx -= ui::text(list, f.regular, here, fx, 296, 20, kWhite.with_alpha(0.75f), gfx::Align::right) + 20;
        std::vector<const psplay::social::Member *> faces;
        for (const auto &m : mem) if (m.online && faces.size() < 5) faces.push_back(&m);
        for (std::size_t k = 0; k < faces.size(); ++k)
        {   // left to right: each face over the previous one's edge
            const float cx = fx - 23 - (faces.size() - 1 - k) * 32.0f;
            list.circle(cx, 287, 26, sc_col(0x05121a));
            bp_avatar(list, cx, 287, 23, faces[k]->name, faces[k]->avatar_v > 0 ? psplay::social::avatar_url(faces[k]->id, faces[k]->avatar_v) : std::string(), false);
        }
    }
    void sc_side_hint(gfx::DrawList &list, float x, float y, ui::Button b, const std::string &t, bool primary) const
    {
        const Rect r{x, y, 440, 70};
        list.rounded_rect(r, 20, primary ? sc_col(0x12c2a3) : kWhite.with_alpha(0.04f));
        sc_btn(list, b, r.x + 18, r.cy(), 34);
        ui::text(list, primary ? context_.fonts.semibold : context_.fonts.regular, bp_fit(context_.fonts.regular, t, 22, 360), r.x + 66, r.y + 44, 22, primary ? sc_col(0x03241d) : kWhite);
    }
    // the height a chat line needs (wrapped body, reply, file card, reactions)
    struct ScLine { std::vector<std::string> lines; float h = 0; };
    ScLine sc_line_layout(const psplay::social::RMsg &m) const
    {
        ScLine l;
        l.lines = context_.fonts.regular.font->wrap(m.body, ui::scaled_size(26), 880);
        if (l.lines.size() > 5) { l.lines.resize(5); l.lines.back() += " \xE2\x80\xA6"; }
        if (l.lines.empty()) l.lines.push_back(std::string());
        l.h = 14 + l.lines.size() * 36.0f + (m.reply_to ? 30.0f : 0.0f) + (!m.share_id.empty() ? 86.0f : 0.0f) + (!m.reactions.empty() ? 46.0f : 0.0f) + 10;
        return l;
    }
    void sc_draw_chat(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        std::vector<psplay::social::RMsg> msgs;
        psplay::social::RoomInfo info;
        std::vector<psplay::social::Seen> seen;
        bool ready = false;
        {
            std::lock_guard<std::mutex> lk(sc_mx_);
            msgs = sc_msgs_; info = sc_info_;
            if (sc_seen_gid_ == sc_room_.gid) seen = sc_seen_;
            ready = sc_msgs_gid_ == (sc_room_.global ? std::string("global") : sc_room_.gid);
        }
        const std::string my = psplay::social::user_id();
        const Rect area{96, 340, 1210, 610};
        if (!ready) ui::text(list, f.regular, T("Loading...", "Caricamento..."), area.cx(), area.cy(), 26, kWhite.with_alpha(0.5f), gfx::Align::center);
        else if (msgs.empty()) ui::text(list, f.regular, T("No messages yet: write the first one (Triangle)", "Nessun messaggio: scrivi il primo (Triangolo)"), area.cx(), area.cy(), 26, kWhite.with_alpha(0.5f), gfx::Align::center);
        else
        {
            list.push_clip(area);
            const int n = static_cast<int>(msgs.size());
            const int sel = std::clamp(sc_msel_, 0, n - 1);   // 0 = the newest
            // the selected line stays on screen: the bottom is the newest, or the selected one when it is higher up
            float y = area.y + area.h - 8;
            int start = n - 1;
            {
                float acc = 0;
                for (int k = 0; k < sel; ++k) { acc += sc_line_layout(msgs[static_cast<std::size_t>(n - 1 - k)]).h; }
                const float selh = sc_line_layout(msgs[static_cast<std::size_t>(n - 1 - sel)]).h;
                while (acc + selh > area.h - 20 && start > n - 1 - sel)
                {
                    acc -= sc_line_layout(msgs[static_cast<std::size_t>(start)]).h;
                    --start;
                }
            }
            for (int i = start; i >= 0 && y > area.y; --i)
            {
                const auto &m = msgs[static_cast<std::size_t>(i)];
                const ScLine L = sc_line_layout(m);
                const float top = y - L.h;
                const bool mine = !my.empty() && m.uid == my, foc = (n - 1 - i) == sel;
                if (foc) list.rounded_rect({area.x, top + 2, area.w, L.h - 4}, 18, kWhite.with_alpha(0.05f));
                ui::text(list, f.semibold, mine ? std::string(T("You", "Tu")) : bp_fit(f.semibold, m.user, 21, 180), 286, top + 38, 21, mine ? sc_col(0xb3a8ff) : sc_col(0x7fe6d3), gfx::Align::right);
                if (m.at.size() >= 16) ui::text(list, f.regular, m.at.substr(11, 5), 286, top + 62, 17, kWhite.with_alpha(0.4f), gfx::Align::right);
                if (mine && !sc_room_.global && !sc_room_.mod && m.at.size() >= 16)
                {   // b100: one tick sent, two seen (teal: everyone in the room / the other person)
                    int rd = 0;
                    for (const auto &s : seen) rd += s.last >= m.id ? 1 : 0;
                    const int others = sc_room_.dm ? 1 : std::max(1, (info.members ? info.members : sc_room_.members) - 1);
                    const Color tc = rd >= others ? sc_col(0x7fe6d3) : kWhite.with_alpha(0.45f);
                    const float tx = 286 - sc_w(f.regular, m.at.substr(11, 5), 17) - 10, ty0 = top + 55;
                    auto tick = [&](float x) { list.line(x - 13, ty0, x - 8, ty0 + 5, 2.5f, tc); list.line(x - 8, ty0 + 5, x, ty0 - 5, 2.5f, tc); };
                    tick(tx);
                    if (rd > 0) tick(tx - 8);
                }
                list.rounded_rect({306, top + 12, foc ? 4.0f : 3.0f, L.h - 22}, 2, foc ? kWhite : mine ? sc_col(0x6b5bd6) : kWhite.with_alpha(0.12f));
                float ty = top + 12;
                if (m.reply_to)
                {
                    const std::string q = (m.reply_user.empty() ? std::string("?") : m.reply_user) + ": " + m.reply_body;
                    list.rounded_rect({330, ty + 6, 3, 20}, 1, sc_col(0x6b5bd6));
                    ui::text(list, f.regular, bp_fit(f.regular, q, 19, 860), 344, ty + 23, 19, kWhite.with_alpha(0.5f));
                    ty += 30;
                }
                for (const auto &ln : L.lines) { ui::text(list, f.regular, ln, 330, ty + 28, 26, kWhite.with_alpha(0.93f)); ty += 36; }
                if (!m.share_id.empty())
                {
                    const Rect fc{330, ty + 8, 660, 72};
                    list.rounded_rect(fc, 18, kWhite.with_alpha(0.07f));
                    sc_kind_tile(list, {fc.x + 12, fc.y + 10, 52, 52}, m.share_kind);
                    ui::text(list, f.semibold, bp_fit(f.semibold, m.share_title, 21, 420), fc.x + 80, fc.y + 32, 21, kWhite);
                    ui::text(list, f.regular, sc_kind_name(m.share_kind) + "  \xC2\xB7  " + sc_size(m.share_size), fc.x + 80, fc.y + 58, 17, kWhite.with_alpha(0.55f));
                    const std::string dl = T("Download", "Scarica");
                    const float dw = sc_w(f.semibold, dl, 18) + 36;
                    list.rounded_rect({fc.x + fc.w - dw - 14, fc.y + 14, dw, 44}, 22, foc ? sc_col(0x12c2a3) : kWhite.with_alpha(0.1f));
                    ui::text(list, f.semibold, dl, fc.x + fc.w - 14 - dw / 2, fc.y + 43, 18, foc ? sc_col(0x03241d) : kWhite, gfx::Align::center);
                    ty += 86;
                }
                if (!m.reactions.empty())
                {   // "heart:3,star:1"
                    float rx = 330;
                    std::size_t p = 0;
                    while (p < m.reactions.size())
                    {
                        const std::size_t e = m.reactions.find(',', p);
                        const std::string part = m.reactions.substr(p, e == std::string::npos ? std::string::npos : e - p);
                        const std::size_t c = part.find(':');
                        if (c != std::string::npos)
                        {
                            const std::string k = part.substr(0, c), cnt = part.substr(c + 1);
                            const bool me = ("," + m.mine + ",").find("," + k + ",") != std::string::npos;
                            const float w = 60 + sc_w(f.semibold, cnt, 17);
                            list.rounded_rect({rx, ty + 6, w, 34}, 17, me ? sc_col(0x12c2a3, 0.25f) : kWhite.with_alpha(0.08f));
                            sc_react_icon(list, k, rx + 22, ty + 23, 22);
                            ui::text(list, f.semibold, cnt, rx + 40, ty + 29, 17, me ? sc_col(0x7fe6d3) : kWhite.with_alpha(0.85f));
                            rx += w + 8;
                        }
                        if (e == std::string::npos) break;
                        p = e + 1;
                    }
                }
                y = top;
            }
            list.pop_clip();
        }
        // the side: what the buttons do, the pinned message, slow mode / mute
        const Rect pn{1344, 340, 480, 610};
        sc_panel(list, pn, 28);
        ui::text(list, f.semibold, T("Actions", "Azioni"), pn.x + 20, pn.y + 42, 23, kWhite);
        sc_side_hint(list, pn.x + 20, pn.y + 62, ui::Button::triangle, T("Write", "Scrivi"), true);
        sc_side_hint(list, pn.x + 20, pn.y + 142, ui::Button::cross, T("Reply to the message", "Rispondi al messaggio"), false);
        sc_side_hint(list, pn.x + 20, pn.y + 222, ui::Button::options, T("Reactions, file, more", "Reazioni, file, altro"), false);
        float py = pn.y + 312;
        if (!info.muted_until.empty())
        {
            ui::paragraph(list, f.semibold, std::string(T("You are muted until ", "Sei silenziato fino alle ")) + (info.muted_until.size() >= 16 ? info.muted_until.substr(11, 5) + " UTC" : info.muted_until), pn.x + 20, py + 24, 19, 440, 26, sc_col(0xffb36b), 2);
            py += 64;
        }
        else if (info.slow > 0)
        {
            ui::text(list, f.regular, std::string(T("Slow mode: ", "Modalita' lenta: ")) + std::to_string(info.slow) + T(" s between messages", " s tra i messaggi"), pn.x + 20, py + 24, 19, sc_col(0xffc14d));
            py += 44;
        }
        if (!info.pinned_body.empty())
        {
            const Rect pb{pn.x + 20, py, 440, pn.y + pn.h - 20 - py};
            list.rounded_rect(pb, 20, sc_col(0x6b5bd6, 0.18f));
            ui::text(list, f.semibold, T("Pinned message", "Messaggio fissato"), pb.x + 20, pb.y + 34, 17, sc_col(0xb3a8ff));
            ui::paragraph(list, f.regular, info.pinned_user + ": " + info.pinned_body, pb.x + 20, pb.y + 64, 19, 400, 27, kWhite.with_alpha(0.85f), std::max(1, static_cast<int>((pb.h - 70) / 27)));
        }
    }
    void sc_draw_files(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        std::vector<psplay::social::RFile> files;
        psplay::social::Allowance al;
        std::string fk;
        { std::lock_guard<std::mutex> lk(sc_mx_); files = sc_files_; al = sc_allow_; fk = sc_file_kind_; }
        float x = 96;
        for (const char *k : {"", "save", "cheats", "theme", "screenshot", "settings"}) x += sc_chip(list, x, 336, sc_kind_plural(k), fk == k, 44, 19) + 10;
        const int n = static_cast<int>(files.size());
        if (n == 0) ui::text(list, f.regular, T("No files here yet: share one (Triangle)", "Ancora nessun file qui: condividine uno (Triangolo)"), 96, 440, 24, kWhite.with_alpha(0.5f));
        const int off = std::max(0, std::min(sc_filesel_ - 4, n - 5));
        const long long now = static_cast<long long>(std::time(nullptr));
        for (int i = off; i < n && i < off + 5; ++i)
        {
            const auto &fl = files[static_cast<std::size_t>(i)];
            const Rect r{96, 398 + (i - off) * 106.0f, 1210, 94};
            const bool foc = i == sc_filesel_;
            list.rounded_rect(r, 22, kWhite.with_alpha(foc ? 0.08f : 0.04f));
            sc_kind_tile(list, {r.x + 20, r.y + 18, 58, 58}, fl.kind);
            const float tw = ui::text(list, f.semibold, bp_fit(f.semibold, fl.title, 23, 640), r.x + 100, r.y + 42, 23, kWhite);
            if (fl.pinned)
            {
                const std::string pt = T("pinned", "fissato");
                const float pw = sc_w(f.semibold, pt, 15) + 18;
                list.rounded_rect({r.x + 112 + tw, r.y + 22, pw, 26}, 8, sc_col(0xffc14d));
                ui::text(list, f.semibold, pt, r.x + 112 + tw + pw / 2, r.y + 40, 15, sc_col(0x2a1a00), gfx::Align::center);
            }
            const std::string sub = sc_kind_name(fl.kind) + (fl.title_id.empty() ? std::string() : " " + fl.title_id) + "  \xC2\xB7  " + sc_size(fl.size) + T("  \xC2\xB7  by ", "  \xC2\xB7  da ") + fl.owner_name;
            ui::text(list, f.regular, bp_fit(f.regular, sub, 18, 760), r.x + 100, r.y + 72, 18, kWhite.with_alpha(0.55f));
            ui::text(list, f.semibold, std::to_string(fl.downloads) + T(" downloads", " download"), r.x + r.w - 24, r.y + 40, 18, kWhite, gfx::Align::right);
            std::string ex;
            bool soon = false;
            if (fl.pinned || fl.expires.empty()) ex = T("never expires", "non scade");
            else
            {
                const long long d = (psplay::social::iso_secs(fl.expires) - now + 86399) / 86400;
                soon = d <= 3;
                ex = d <= 1 ? std::string(T("expires today", "scade oggi")) : std::string(T("expires in ", "scade tra ")) + std::to_string(d) + T(" days", " giorni");
            }
            ui::text(list, f.regular, ex, r.x + r.w - 24, r.y + 68, 18, soon ? sc_col(0xffb36b) : kWhite.with_alpha(0.6f), gfx::Align::right);
            if (foc) sc_focus(list, r, 22);
        }
        // the side: the room's space, my uploads today, the button with its countdown
        const Rect pn{1344, 336, 480, 300};
        sc_panel(list, pn, 26);
        ui::text(list, f.semibold, T("The room's space", "Spazio della stanza"), pn.x + 24, pn.y + 40, 21, kWhite.with_alpha(0.85f));
        sc_bar(list, pn.x + 24, pn.y + 56, 432, al.room_bytes_max ? static_cast<double>(al.room_bytes) / al.room_bytes_max : 0.0, false);
        ui::text(list, f.regular, sc_size(al.room_bytes) + T(" of ", " di ") + sc_size(al.room_bytes_max), pn.x + 24, pn.y + 98, 18, kWhite.with_alpha(0.65f));
        ui::text(list, f.regular, std::string(T("pinned ", "fissati ")) + std::to_string(al.pins) + T(" of ", " di ") + std::to_string(al.pins_max), pn.x + 456, pn.y + 98, 18, kWhite.with_alpha(0.65f), gfx::Align::right);
        ui::text(list, f.semibold, T("Your uploads today", "I tuoi invii di oggi"), pn.x + 24, pn.y + 142, 21, kWhite.with_alpha(0.85f));
        sc_bar(list, pn.x + 24, pn.y + 158, 432, al.day_files_max ? static_cast<double>(al.day_files) / al.day_files_max : 0.0, true);
        ui::text(list, f.regular, std::to_string(al.day_files) + T(" of ", " di ") + std::to_string(al.day_files_max) + T(" files", " file"), pn.x + 24, pn.y + 200, 18, kWhite.with_alpha(0.65f));
        ui::text(list, f.regular, sc_size(al.day_bytes) + T(" of ", " di ") + sc_size(al.day_bytes_max), pn.x + 456, pn.y + 200, 18, kWhite.with_alpha(0.65f), gfx::Align::right);
        const int wait = sc_wait_left();
        const Rect cta{pn.x + 24, pn.y + 222, 432, 62};
        if (wait > 0)
        {
            list.rounded_rect(cta, 31, kWhite.with_alpha(0.08f));
            char t[64];
            std::snprintf(t, sizeof t, "%s %d:%02d", T("Next upload in", "Prossimo invio tra"), wait / 60, wait % 60);
            ui::text(list, f.semibold, t, cta.cx(), cta.y + 40, 21, kWhite.with_alpha(0.75f), gfx::Align::center);
        }
        else
        {
            list.rounded_rect(cta, 31, sc_col(0x12c2a3));
            const std::string t = T("Share a file", "Condividi un file");
            const float w = sc_w(f.semibold, t, 21) + 44;
            sc_btn(list, ui::Button::triangle, cta.cx() - w / 2, cta.cy(), 32);
            ui::text(list, f.semibold, t, cta.cx() - w / 2 + 44, cta.y + 40, 21, sc_col(0x03241d));
        }
        ui::paragraph(list, f.regular, std::string(T("To keep PS Play Social free: at most ", "Per tenere PS Play Social gratuito: al massimo ")) + sc_size(al.max_file)
                      + T(" per file, ", " per file, ") + std::to_string(al.day_files_max) + T(" files and ", " file e ") + sc_size(al.day_bytes_max)
                      + T(" a day, one upload every 2 minutes. Files nobody pinned expire after ", " al giorno, un invio ogni 2 minuti. I file non fissati scadono dopo ")
                      + std::to_string(al.ttl_days) + T(" days; each file downloads once and stays on the console.", " giorni; ogni file si scarica una volta e resta nella console."),
                      pn.x + 4, pn.y + pn.h + 40, 17, 470, 25, kWhite.with_alpha(0.5f), 9);
    }
    void sc_draw_members(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        std::vector<psplay::social::Member> mem;
        psplay::social::RoomInfo info;
        { std::lock_guard<std::mutex> lk(sc_mx_); mem = sc_members_; info = sc_info_; }
        const int n = static_cast<int>(mem.size());
        const int off = std::max(0, std::min(sc_memsel_ - 5, n - 6));
        for (int i = off; i < n && i < off + 6; ++i)
        {
            const auto &m = mem[static_cast<std::size_t>(i)];
            const Rect r{96, 340 + (i - off) * 96.0f, 1210, 84};
            const bool foc = i == sc_memsel_;
            list.rounded_rect(r, 22, kWhite.with_alpha(foc ? 0.08f : 0.04f));
            bp_avatar(list, r.x + 50, r.cy(), 29, m.name, m.avatar_v > 0 ? psplay::social::avatar_url(m.id, m.avatar_v) : std::string(), m.online);
            ui::text(list, f.semibold, bp_fit(f.semibold, m.name, 23, 600), r.x + 96, r.y + 38, 23, kWhite);
            ui::text(list, f.regular, bp_fit(f.regular, m.online ? (m.activity.empty() ? std::string("online") : m.activity) : std::string("offline"), 17, 600), r.x + 96, r.y + 64, 17, m.online ? sc_col(0x7fe6d3) : kWhite.with_alpha(0.45f));
            std::string role = sc_role_name(m.role);
            Color bg = m.role == "owner" ? sc_col(0xffc14d) : m.role == "admin" ? sc_col(0x6b5bd6) : m.role == "mod" ? sc_col(0x4f7cff) : kWhite.with_alpha(0.08f);
            Color fg = m.role == "owner" ? sc_col(0x2a1a00) : m.role == "member" ? kWhite.with_alpha(0.7f) : kWhite;
            if (!m.muted_until.empty()) { role = T("Muted", "Silenziato"); bg = sc_col(0xff8a4d, 0.2f); fg = sc_col(0xffb36b); }
            const float bw = sc_w(f.semibold, role, 17) + 32;
            list.rounded_rect({r.x + r.w - bw - 22, r.y + 23, bw, 38}, 19, bg);
            ui::text(list, f.semibold, role, r.x + r.w - 22 - bw / 2, r.y + 48, 17, fg, gfx::Align::center);
            if (foc) sc_focus(list, r, 22);
        }
        const Rect pn{1344, 340, 480, 190};
        sc_panel(list, pn, 26);
        ui::text(list, f.semibold, T("Invite code", "Codice invito"), pn.x + 24, pn.y + 40, 21, kWhite.with_alpha(0.85f));
        if (!info.code.empty())
        {
            ui::text(list, sc_tf(), ui::upper(info.code), pn.x + 24, pn.y + 116, 64, kWhite, gfx::Align::left, 6.0f);
            ui::text(list, f.regular, T("Who has the code can join  \xC2\xB7  Options: new code", "Chi ha il codice puo' entrare  \xC2\xB7  Options: nuovo codice"), pn.x + 24, pn.y + 160, 16, kWhite.with_alpha(0.55f));
        }
        else ui::paragraph(list, f.regular, T("Only the admins see the code. Triangle invites a friend directly.", "Il codice lo vedono gli admin. Con Triangolo inviti direttamente un amico."), pn.x + 24, pn.y + 84, 20, 432, 28, kWhite.with_alpha(0.65f), 3);
        const Rect rr{1344, 548, 480, 300};
        sc_panel(list, rr, 26);
        ui::text(list, f.semibold, T("Room rules", "Regole della stanza"), rr.x + 24, rr.y + 40, 21, kWhite.with_alpha(0.85f));
        const std::string pol = info.share_policy == "admins" ? T("Admins only", "Solo admin") : info.share_policy == "members3d" ? T("Members for 3 days", "Membri da 3 giorni") : T("Every member", "Tutti i membri");
        const std::pair<std::string, std::string> kv[4] = {
            {T("Visibility", "Visibilita'"), info.priv ? T("Private", "Privata") : T("Public", "Pubblica")},
            {T("Who shares files", "Chi condivide file"), pol},
            {T("Slow mode", "Modalita' lenta"), info.slow ? std::to_string(info.slow) + " s" : std::string(T("Off", "Spenta"))},
            {T("Pinned files", "File fissati"), std::to_string(info.pins) + T(" of 5", " di 5")}};
        for (int i = 0; i < 4; ++i)
        {
            const float yy = rr.y + 62 + i * 56.0f;
            list.rounded_rect({rr.x + 24, yy, 432, 1.5f}, 0, kWhite.with_alpha(0.06f));
            ui::text(list, f.regular, kv[i].first, rr.x + 24, yy + 36, 19, kWhite.with_alpha(0.65f));
            ui::text(list, f.semibold, kv[i].second, rr.x + 456, yy + 36, 19, kWhite, gfx::Align::right);
        }
    }
    // the Info rows: label, value, the action of Cross ("" = information)
    std::vector<ScItem> sc_info_rows() const
    {
        psplay::social::RoomInfo info;
        { std::lock_guard<std::mutex> lk(sc_mx_); info = sc_info_; }
        const bool adm = sc_rank(info.my_role) >= 3;
        std::vector<ScItem> v;
        v.push_back({T("Name", "Nome"), info.name, adm ? "rname" : ""});
        v.push_back({T("Description", "Descrizione"), info.desc.empty() ? std::string(T("none", "nessuna")) : info.desc, adm ? "rdesc" : ""});
        v.push_back({T("Visibility", "Visibilita'"), info.priv ? T("Private", "Privata") : T("Public", "Pubblica"), adm ? "sub:priv" : ""});
        v.push_back({T("Category", "Categoria"), sc_cat_name(info.category), adm ? "sub:cat" : ""});
        v.push_back({T("Who shares files", "Chi condivide file"), info.share_policy == "admins" ? T("Admins only", "Solo admin") : info.share_policy == "members3d" ? T("Members for 3 days", "Membri da 3 giorni") : T("Every member", "Tutti i membri"), adm ? "sub:pol" : ""});
        v.push_back({T("Slow mode", "Modalita' lenta"), info.slow ? std::to_string(info.slow) + " s" : std::string(T("Off", "Spenta")), adm ? "sub:slow" : ""});
        if (adm) v.push_back({T("Invite code", "Codice invito"), ui::upper(info.code), "rcode"});
        v.push_back({T("Invite a friend", "Invita un amico"), "", "rinvite"});
        v.push_back({T("Leave the room", "Esci dalla stanza"), "", "leave:" + info.id, true});
        if (info.my_role == "owner") v.push_back({T("Delete the room", "Elimina la stanza"), "", "rdel:" + info.id, true});
        return v;
    }
    void sc_draw_info(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        const std::vector<ScItem> rows = sc_info_rows();
        psplay::social::RoomInfo info;
        { std::lock_guard<std::mutex> lk(sc_mx_); info = sc_info_; }
        const int n = static_cast<int>(rows.size());
        const int off = std::max(0, std::min(sc_infosel_ - 6, n - 7));
        for (int i = off; i < n && i < off + 7; ++i)
        {
            const auto &it = rows[static_cast<std::size_t>(i)];
            const Rect r{96, 340 + (i - off) * 86.0f, 1210, 76};
            const bool foc = i == sc_infosel_;
            list.rounded_rect(r, 20, kWhite.with_alpha(foc ? 0.08f : 0.04f));
            ui::text(list, f.semibold, it.label, r.x + 26, r.y + 47, 22, it.danger ? sc_col(0xff8a8a) : kWhite);
            ui::text(list, f.regular, bp_fit(f.regular, it.sub, 21, 700), r.x + r.w - 26, r.y + 47, 21, it.action.empty() ? kWhite.with_alpha(0.55f) : sc_col(0x7fe6d3), gfx::Align::right);
            if (foc) sc_focus(list, r, 20);
        }
        const Rect pn{1344, 340, 480, 240};
        sc_panel(list, pn, 26);
        ui::text(list, f.semibold, T("About the room", "La stanza"), pn.x + 24, pn.y + 40, 21, kWhite.with_alpha(0.85f));
        std::string since = info.created.size() >= 10 ? info.created.substr(8, 2) + "/" + info.created.substr(5, 2) + "/" + info.created.substr(0, 4) : std::string();
        ui::paragraph(list, f.regular, std::string(T("Founded by ", "Fondata da ")) + info.owner_name + (since.empty() ? std::string() : std::string(T(" on ", " il ")) + since) + ".  "
                      + std::to_string(info.members) + T(" members, ", " membri, ") + std::to_string(info.online) + " online.  " + std::to_string(info.files) + T(" files, ", " file, ") + sc_size(info.files_bytes) + ".",
                      pn.x + 24, pn.y + 80, 20, 432, 30, kWhite.with_alpha(0.7f), 5);
        ui::paragraph(list, f.regular, sc_rank(info.my_role) >= 3 ? T("You manage this room: Cross changes a setting, Options lists them all.", "Gestisci questa stanza: Croce cambia un'impostazione, Options le elenca tutte.")
                                                                 : T("Only the admins change the settings.", "Solo gli admin cambiano le impostazioni."),
                      pn.x + 4, pn.y + pn.h + 40, 18, 470, 26, kWhite.with_alpha(0.5f), 4);
    }

    void sc_draw_news(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        std::vector<psplay::social::Notif> ns;
        std::vector<psplay::social::Post> ps;
        { std::lock_guard<std::mutex> lk(sc_mx_); ns = sc_notifs_; ps = sc_posts_; }
        sc_bigtitle(list, T("NEWS", "NOVIT\xC3\x80"), 220, 84);
        const int n = static_cast<int>(ns.size());
        if (n == 0) ui::text(list, f.regular, T("No notifications", "Nessuna notifica"), 96, 300, 22, kWhite.with_alpha(0.5f));
        const int off = std::max(0, std::min(sc_nsel_ - 5, n - 6));
        for (int i = off; i < n && i < off + 6; ++i)
        {
            const auto &x = ns[static_cast<std::size_t>(i)];
            const Rect r{96, 262 + (i - off) * 112.0f, 820, 100};
            const bool foc = sc_zone_ == 0 && i == sc_nsel_;
            list.rounded_rect(r, 20, !x.read ? sc_col(0x12c2a3, 0.10f) : kWhite.with_alpha(0.04f));
            if (x.kind == "share_expiring")
            {
                list.rounded_rect({r.x + 20, r.y + 24, 52, 52}, 14, sc_col(0xffb36b));
                ui::text(list, f.semibold, "!", r.x + 46, r.y + 61, 30, sc_col(0x2a1a00), gfx::Align::center);
            }
            else bp_avatar(list, r.x + 46, r.y + 50, 26, x.actor_name, x.actor_avatar_v > 0 ? psplay::social::avatar_url(x.actor, x.actor_avatar_v) : std::string(), false);
            ui::paragraph(list, f.regular, sb_notif_text(x), r.x + 90, r.y + 40, 20, 600, 28, kWhite.with_alpha(0.85f), 2);
            ui::text(list, f.regular, psplay::social::ago(x.when), r.x + r.w - 20, r.y + 36, 16, kWhite.with_alpha(0.45f), gfx::Align::right);
            if (foc) sc_focus(list, r, 20);
        }
        // the board
        const Rect cb{968, 200, 856, 72};
        list.rounded_rect(cb, 36, kWhite.with_alpha(0.06f));
        sc_btn(list, ui::Button::triangle, cb.x + 18, cb.cy(), 36);
        ui::text(list, f.regular, T("Write a post for your friends...", "Scrivi un post per i tuoi amici..."), cb.x + 70, cb.y + 45, 22, kWhite.with_alpha(0.5f));
        const int pn = static_cast<int>(ps.size());
        if (pn == 0) ui::text(list, f.regular, T("Nothing on the board yet", "Ancora niente in bacheca"), 990, 330, 22, kWhite.with_alpha(0.5f));
        const int poff = std::max(0, std::min(sc_posel_ - 2, pn - 3));
        for (int i = poff; i < pn && i < poff + 3; ++i)
        {
            const auto &p = ps[static_cast<std::size_t>(i)];
            const Rect r{968, 292 + (i - poff) * 220.0f, 856, 206};
            const bool foc = sc_zone_ == 1 && i == sc_posel_;
            list.rounded_rect(r, 24, kWhite.with_alpha(foc ? 0.08f : 0.04f));
            bp_avatar(list, r.x + 46, r.y + 44, 24, p.name, p.avatar_v > 0 ? psplay::social::avatar_url(p.uid, p.avatar_v) : std::string(), false);
            ui::text(list, f.semibold, p.name, r.x + 84, r.y + 40, 21, kWhite);
            ui::text(list, f.regular, psplay::social::ago(p.when), r.x + 84, r.y + 64, 16, kWhite.with_alpha(0.5f));
            ui::paragraph(list, f.regular, p.body, r.x + 24, r.y + 104, 21, 808, 30, kWhite.with_alpha(0.88f), 2);
            sc_react_icon(list, "heart", r.x + 36, r.y + 176, 20);
            ui::text(list, f.semibold, std::to_string(p.likes), r.x + 54, r.y + 183, 18, p.liked ? sc_col(0xff8fc8) : kWhite.with_alpha(0.7f));
            ui::text(list, f.regular, std::to_string(p.comments) + T(" comments", " commenti"), r.x + 110, r.y + 183, 18, kWhite.with_alpha(0.6f));
            if (foc) sc_focus(list, r, 24);
        }
    }
    // the Friends lists as rows: kind 0 header, 1 request, 2 friend, 3 sent, 4 search, 5 suggestion, 6 blocked, 7 privacy
    struct ScRow { int kind = 0; std::string id, name, sub; long long avatar_v = 0; bool online = false; };
    std::vector<ScRow> sc_friend_rows(bool right) const
    {
        std::vector<ScRow> v;
        std::vector<psplay::social::Person> ppl;
        std::vector<psplay::social::LobbyFriend> lob;
        std::vector<psplay::social::Sugg> sg;
        std::size_t nb = 0;
        std::string freq;
        std::map<std::string, psplay::social::LastPlayed> lp;
        { std::lock_guard<std::mutex> lk(sc_mx_); ppl = sc_people_; lob = sc_lobby_; sg = sc_sugg_; nb = sc_blocks_.size(); freq = sc_prefs_.friend_req; lp = sc_lp_; }
        if (!right)
        {
            for (int pass = 0; pass < 3; ++pass)
            {
                const char *st = pass == 0 ? "request" : pass == 1 ? "friend" : "sent";
                int c = 0;
                for (const auto &p : ppl) c += p.state == st ? 1 : 0;
                if (!c) continue;
                v.push_back({0, "", pass == 0 ? T("Requests", "Richieste") : pass == 1 ? T("Your friends", "I tuoi amici") : T("Sent", "Inviate"), std::to_string(c)});
                for (const auto &p : ppl)
                {
                    if (p.state != st) continue;
                    std::string sub = pass == 0 ? T("wants to be your friend", "vuole essere tuo amico") : pass == 2 ? T("waiting for an answer", "in attesa di risposta") : p.online ? "online" : "offline";
                    for (const auto &l : lob) if (l.id == p.id && l.online && !l.activity.empty()) sub = l.activity;
                    if (pass == 1)
                    {   // b100: the friend's game ("what I am playing"), unless they are in PS Play right now
                        const auto g = lp.find(p.id);
                        bool live = false;
                        for (const auto &l : lob) live = live || (l.id == p.id && l.online && !l.activity.empty());
                        if (g != lp.end() && !live) { const std::string t = sc_play_text(g->second); if (!t.empty()) sub = t; }
                    }
                    v.push_back({pass + 1, p.id, p.name, sub, p.avatar_v, p.online});
                }
            }
            if (v.empty()) v.push_back({0, "", T("No friends yet: Triangle adds one by name", "Ancora nessun amico: Triangolo ne aggiunge uno per nome"), ""});
            return v;
        }
        v.push_back({4, "", T("Search a username...", "Cerca un nome utente..."), ""});
        if (!sg.empty())
        {
            v.push_back({0, "", T("You may know", "Potresti conoscere"), ""});
            for (const auto &s : sg) v.push_back({5, s.id, s.name, std::string(T("In ", "In ")) + std::to_string(s.shared) + (s.shared == 1 ? T(" room with you", " stanza con te") : T(" rooms with you", " stanze con te")), s.avatar_v, s.online});
        }
        v.push_back({0, "", T("Safety", "Sicurezza"), ""});
        v.push_back({6, "", T("Blocked users", "Utenti bloccati"), std::to_string(nb)});
        v.push_back({7, "", T("Who can ask for your friendship", "Chi puo' chiederti l'amicizia"), freq == "nobody" ? T("Nobody", "Nessuno") : freq == "rooms" ? T("People in your rooms", "Chi e' nelle tue stanze") : T("Everyone", "Tutti")});
        return v;
    }
    void sc_draw_friend_col(gfx::DrawList &list, const std::vector<ScRow> &rows, float x, float w, int sel, bool active) const
    {
        const ui::Fonts &f = context_.fonts;
        // keep the selected row visible: rows from 'first' until the space ends (y 262..950)
        int first = 0;
        {
            float h = 0;
            for (int i = sel; i >= 0; --i) { h += rows[static_cast<std::size_t>(i)].kind == 0 ? 52.0f : 88.0f; if (h > 680) { first = i + 1; break; } }
        }
        float y = 262;
        for (int i = first; i < static_cast<int>(rows.size()) && y < 940; ++i)
        {
            const auto &r = rows[static_cast<std::size_t>(i)];
            if (r.kind == 0)
            {
                ui::text(list, f.semibold, r.name + (r.sub.empty() ? std::string() : "  \xC2\xB7  " + r.sub), x + 4, y + 34, 22, kWhite.with_alpha(0.9f));
                y += 52;
                continue;
            }
            const Rect rr{x, y, w, 78};
            const bool foc = active && i == sel;
            list.rounded_rect(rr, 20, r.kind == 1 ? sc_col(0x6b5bd6, 0.16f) : kWhite.with_alpha(foc ? 0.08f : 0.04f));
            float tx = rr.x + 24;
            if (r.kind <= 3 || r.kind == 5) { bp_avatar(list, rr.x + 46, rr.cy(), 27, r.name, r.avatar_v > 0 ? psplay::social::avatar_url(r.id, r.avatar_v) : std::string(), r.online); tx = rr.x + 88; }
            if (r.kind == 4) { sc_btn(list, ui::Button::triangle, rr.x + 18, rr.cy(), 34); tx = rr.x + 66; }
            ui::text(list, r.kind == 4 ? f.regular : f.semibold, bp_fit(f.semibold, r.name, 22, w - 300), tx, rr.y + (r.kind == 4 ? 48.0f : 36.0f), 22, r.kind == 4 ? kWhite.with_alpha(0.5f) : kWhite);
            if (r.kind != 4 && r.kind < 6) ui::text(list, f.regular, bp_fit(f.regular, r.sub, 17, w - 300), tx, rr.y + 62, 17, r.kind == 2 && r.online ? sc_col(0x7fe6d3) : kWhite.with_alpha(0.55f));
            const char *right = r.kind == 1 ? T("Accept", "Accetta") : r.kind == 2 ? T("Message", "Messaggio") : r.kind == 5 ? T("Add", "Aggiungi") : nullptr;
            if (r.kind >= 6) ui::text(list, f.semibold, bp_fit(f.semibold, r.sub, 19, 260), rr.x + rr.w - 24, rr.y + 48, 19, sc_col(0x7fe6d3), gfx::Align::right);
            else if (right && foc)
            {
                const float bw = sc_w(f.semibold, right, 18) + 70;
                list.rounded_rect({rr.x + rr.w - bw - 18, rr.y + 16, bw, 46}, 23, r.kind == 1 ? sc_col(0x12c2a3) : kWhite.with_alpha(0.12f));
                sc_btn(list, ui::Button::cross, rr.x + rr.w - bw - 6, rr.y + 39, 26);
                ui::text(list, f.semibold, right, rr.x + rr.w - bw + 28, rr.y + 46, 18, r.kind == 1 ? sc_col(0x03241d) : kWhite);
            }
            if (foc) sc_focus(list, rr, 20);
            y += 88;
        }
    }
    void sc_draw_friends(gfx::DrawList &list) const
    {
        sc_bigtitle(list, T("FRIENDS", "AMICI"), 220, 84);
        sc_draw_friend_col(list, sc_friend_rows(false), 96, 820, sc_flsel_, sc_zone_ == 0);
        sc_draw_friend_col(list, sc_friend_rows(true), 968, 856, sc_frsel_, sc_zone_ == 1);
    }
    std::vector<ScItem> sc_profile_rows() const
    {
        psplay::social::Prefs p;
        std::size_t nb = 0;
        { std::lock_guard<std::mutex> lk(sc_mx_); p = sc_prefs_; nb = sc_blocks_.size(); }
        std::vector<ScItem> v;
        v.push_back({T("Your status", "Il tuo stato"), p.status.empty() ? std::string(T("none", "nessuno")) : p.status, "status"});
        v.push_back({T("Bio", "Biografia"), p.bio.empty() ? std::string(T("none", "nessuna")) : p.bio, "bio"});
        v.push_back({T("Profile photo", "Foto del profilo"), T("Change", "Cambia"), "photo"});
        v.push_back({T("Show what I'm doing", "Mostra cosa sto facendo"), p.show_activity ? T("Yes", "Si'") : T("No", "No"), p.show_activity ? "showact:0" : "showact:1"});
        v.push_back({T("Who can ask for your friendship", "Chi puo' chiederti l'amicizia"), p.friend_req == "nobody" ? T("Nobody", "Nessuno") : p.friend_req == "rooms" ? T("People in your rooms", "Chi e' nelle tue stanze") : T("Everyone", "Tutti"), "freqmenu"});
        v.push_back({T("Blocked users", "Utenti bloccati"), std::to_string(nb), "blocks"});
        v.push_back({T("Cloud backup", "Backup nel cloud"), T("Open", "Apri"), "ms:soc:cloud"});
        v.push_back({T("Rules and privacy", "Regole e privacy"), "", "ms:soc:rules"});
        if (p.role == "admin" || p.role == "mod") v.push_back({T("Moderation: every room", "Moderazione: tutte le stanze"), T("Read only, without a trace", "Sola lettura, senza traccia"), "modrooms"});   // b100
        v.push_back({T("Sign out", "Esci dall'account"), "", "signout"});
        v.push_back({T("Delete the account", "Elimina l'account"), "", "msr:soc:delete", true});
        return v;
    }
    void sc_draw_profile(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        psplay::social::Card me;
        psplay::social::Prefs pr;
        std::string av;
        { std::lock_guard<std::mutex> lk(sc_mx_); me = sc_me_; pr = sc_prefs_; av = sc_avatar_; }
        const std::string name = psplay::social::username();
        // the player card
        const Rect c{96, 150, 720, 790};
        list.shadow(c, 34, 40, Color::rgb(0x000000, 0.45f));
        list.gradient_rect(c, 34, sc_col(0x0f3a40), sc_col(0x1b1846));
        list.push_clip(c);
        list.glow({c.x + c.w - 200, c.y - 160, 300, 300}, 150, 180, sc_col(0x12c2a3, 0.30f));
        list.pop_clip();
        list.bordered_rect(c, 34, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.1f));
        bp_avatar(list, c.x + 52 + 95, c.y + 52 + 95, 95, name, av, true);
        sc_title(list, name, c.x + 52, c.y + 400, 92, kWhite, 620);
        float y = c.y + 400;
        if (!pr.bio.empty()) y = ui::paragraph(list, f.regular, pr.bio, c.x + 52, y + 46, 24, 616, 34, kWhite.with_alpha(0.78f), 2) - 34;
        static const char *months_it[12] = {"gennaio", "febbraio", "marzo", "aprile", "maggio", "giugno", "luglio", "agosto", "settembre", "ottobre", "novembre", "dicembre"};
        static const char *months_en[12] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
        const std::string cr = !me.joined.empty() ? me.joined : pr.created;
        if (cr.size() >= 7)
        {
            const int mo = std::clamp(std::atoi(cr.substr(5, 2).c_str()), 1, 12) - 1;
            const char *m = T(months_en[mo], months_it[mo]);
            ui::text(list, f.regular, std::string(T("On PS Play Social since ", "Su PS Play Social da ")) + m + " " + cr.substr(0, 4), c.x + 52, y + 80, 19, kWhite.with_alpha(0.5f));
        }
        const std::string st = !pr.status.empty() ? pr.status : !me.activity.empty() ? me.activity : std::string();
        if (!st.empty())
        {
            const float sw = sc_w(f.regular, st, 21) + 62;
            const Rect sp{c.x + 52, y + 108, std::min(sw, 616.0f), 52};
            list.rounded_rect(sp, 26, Color::rgb(0x000000, 0.25f));
            list.circle(sp.x + 26, sp.cy(), 6, sc_col(0x3ddc84));
            ui::text(list, f.regular, bp_fit(f.regular, st, 21, 560), sp.x + 44, sp.y + 34, 21, sc_col(0x7fe6d3));
        }
        const int nums[4] = {me.friends, me.rooms, me.messages, me.shares};
        const char *labels[4] = {T("friends", "amici"), T("rooms", "stanze"), T("messages", "messaggi"), T("files", "file")};
        for (int i = 0; i < 4; ++i)
        {
            const Rect b{c.x + 52 + i * 157.0f, c.y + c.h - 52 - 104, 145, 104};
            list.rounded_rect(b, 20, Color::rgb(0x000000, 0.25f));
            ui::text(list, sc_tf(), std::to_string(nums[i]), b.x + 16, b.y + 62, 52, kWhite, gfx::Align::left, 1.0f);
            ui::text(list, f.regular, labels[i], b.x + 16, b.y + 90, 17, kWhite.with_alpha(0.65f));
        }
        // achievements (earned only), then the settings
        sc_title(list, T("ACHIEVEMENTS", "TRAGUARDI"), 870, 206, 56, kWhite);
        struct Badge { std::uint32_t col; const char *t; std::string d; };
        std::vector<Badge> bs;
        if (me.founded > 0) bs.push_back({0x6b5bd6, T("Founder", "Fondatore"), std::to_string(me.founded) + (me.founded == 1 ? T(" room made", " stanza creata") : T(" rooms made", " stanze create"))});
        if (me.shares > 0) bs.push_back({0x12c2a3, T("Sharer", "Condivisore"), std::to_string(me.shares) + T(" files shared", " file condivisi")});
        if (me.messages >= 100) bs.push_back({0x4f7cff, T("Talker", "Chiacchierone"), std::to_string(me.messages) + T(" messages", " messaggi")});
        if (me.friends >= 10 && bs.size() < 3) bs.push_back({0xff6fae, T("Everyone's friend", "Amico di tutti"), std::to_string(me.friends) + T(" friends", " amici")});
        if (bs.empty()) ui::text(list, f.regular, T("None yet: make a room or share a file", "Ancora nessuno: crea una stanza o condividi un file"), 870, 262, 21, kWhite.with_alpha(0.5f));
        for (std::size_t i = 0; i < bs.size() && i < 3; ++i)
        {
            const Rect b{870 + i * 324.0f, 226, 306, 108};
            sc_panel(list, b, 22);
            list.rounded_rect({b.x + 18, b.y + 18, 44, 44}, 14, sc_col(bs[i].col));
            ui::text(list, f.semibold, bs[i].t, b.x + 76, b.y + 46, 20, kWhite);
            ui::text(list, f.regular, bs[i].d, b.x + 18, b.y + 92, 16, kWhite.with_alpha(0.55f));
        }
        sc_title(list, T("YOUR SPACE", "IL TUO SPAZIO"), 870, 404, 56, kWhite);
        const std::vector<ScItem> rows = sc_profile_rows();
        const int n = static_cast<int>(rows.size());
        const int off = std::max(0, std::min(sc_prsel_ - 5, n - 6));
        for (int i = off; i < n && i < off + 6; ++i)
        {
            const auto &it = rows[static_cast<std::size_t>(i)];
            const Rect r{870, 426 + (i - off) * 86.0f, 954, 76};
            const bool foc = i == sc_prsel_;
            list.rounded_rect(r, 20, kWhite.with_alpha(foc ? 0.08f : 0.04f));
            ui::text(list, f.semibold, it.label, r.x + 24, r.y + 47, 22, it.danger ? sc_col(0xff8a8a) : kWhite);
            ui::text(list, f.semibold, bp_fit(f.semibold, it.sub, 20, 420), r.x + r.w - 24, r.y + 47, 20, sc_col(0x7fe6d3), gfx::Align::right);
            if (foc) sc_focus(list, r, 20);
        }
    }

    // ---- overlays: the share sheet, someone's card, the Options sheet, the note
    void sc_draw_share(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        std::vector<ScCand> cs;
        psplay::social::Allowance al;
        { std::lock_guard<std::mutex> lk(sc_mx_); cs = sc_cands_; al = sc_allow_; }
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020a0e, 0.72f));
        const Rect s{180, 120, 1560, 820};
        list.shadow(s, 36, 60, Color::rgb(0x000000, 0.6f));
        list.rounded_rect(s, 36, sc_col(0x0b1f27));
        list.bordered_rect(s, 36, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.1f));
        sc_title(list, T("SHARE A FILE", "CONDIVIDI UN FILE"), s.x + 52, s.y + 104, 72, kWhite);
        ui::text(list, f.regular, T("Choose what to send. PS Play compresses it before the upload.", "Scegli cosa mandare. PS Play lo comprime prima di caricarlo."), s.x + 52, s.y + 146, 21, kWhite.with_alpha(0.6f));
        float x = s.x + 52;
        for (int i = 0; i < 5; ++i) x += sc_chip(list, x, s.y + 172, sc_kind_plural(sc_share_kinds(i)), i == sc_share_kind_, 48, 20) + 10;
        const long long maxf = al.max_file > 0 ? al.max_file : (4 << 20);
        const int n = static_cast<int>(cs.size());
        if (sc_scanning_) ui::text(list, f.regular, T("Looking...", "Cerco..."), s.x + 52, s.y + 290, 22, kWhite.with_alpha(0.5f));
        else if (n == 0)
            ui::paragraph(list, f.regular, sc_share_kind_ == 0 ? T("No exported save: export one from a game's Saves menu (Edit saves), then it shows here.", "Nessun salvataggio esportato: esportane uno dal menu Salvataggi di un gioco (Modifica i salvataggi), poi compare qui.")
                                                               : T("Nothing of this type on the console. Files you put in /data/ps_play/share show under Settings.", "Niente di questo tipo sulla console. I file messi in /data/ps_play/share compaiono in Impostazioni."),
                          s.x + 52, s.y + 290, 22, 880, 32, kWhite.with_alpha(0.55f), 4);
        const int off = std::max(0, std::min(sc_share_sel_ - 5, n - 6));
        for (int i = off; i < n && i < off + 6; ++i)
        {
            const auto &c = cs[static_cast<std::size_t>(i)];
            const Rect r{s.x + 52, s.y + 240 + (i - off) * 92.0f, 900, 82};
            const bool foc = i == sc_share_sel_;
            list.rounded_rect(r, 20, foc ? sc_col(0x12c2a3, 0.14f) : kWhite.with_alpha(0.04f));
            sc_kind_tile(list, {r.x + 16, r.y + 15, 52, 52}, sc_share_kinds(sc_share_kind_));
            ui::text(list, f.semibold, bp_fit(f.semibold, c.label, 22, 560), r.x + 88, r.y + 36, 22, kWhite);
            ui::text(list, f.regular, bp_fit(f.regular, c.sub, 17, 560), r.x + 88, r.y + 62, 17, kWhite.with_alpha(0.55f));
            // the raw size: compression usually makes saves and text much smaller, pictures barely
            const bool over = c.size > maxf * (sc_share_kind_ == 3 ? 1 : 6);
            ui::text(list, f.regular, sc_size(c.size) + (over ? std::string(T("  \xC2\xB7  likely too big", "  \xC2\xB7  probabilmente troppo grande")) : std::string()), r.x + r.w - 20, r.y + 48, 19, over ? sc_col(0xff8a8a) : kWhite.with_alpha(0.75f), gfx::Align::right);
            if (foc) sc_focus(list, r, 20);
        }
        // the right column: cooldown ring, today, the room, the button, the rules
        const float rx = s.x + 1000, rw = 508;
        const int wait = sc_wait_left();
        const Rect cb{rx, s.y + 52, rw, 136};
        list.rounded_rect(cb, 24, wait > 0 ? sc_col(0xffc14d, 0.10f) : sc_col(0x12c2a3, 0.10f));
        {   // the ring: segments of a circle, the part still to wait in amber
            const float cx = cb.x + 70, cy = cb.cy(), rr = 46;
            const float frac = wait > 0 && al.wait_s > 0 ? static_cast<float>(wait) / 120.0f : 0.0f;
            for (int k = 0; k < 48; ++k)
            {
                const float a0 = -1.5708f + k * 0.1309f, a1 = a0 + 0.1309f;
                const bool lit = k < static_cast<int>(std::round(std::min(1.0f, frac) * 48));
                list.line(cx + std::cos(a0) * rr, cy + std::sin(a0) * rr, cx + std::cos(a1) * rr, cy + std::sin(a1) * rr, 10.0f, lit ? sc_col(0xffc14d) : kWhite.with_alpha(0.12f));
            }
            char t[16];
            if (wait > 0) std::snprintf(t, sizeof t, "%d:%02d", wait / 60, wait % 60); else std::snprintf(t, sizeof t, "OK");
            ui::text(list, f.semibold, t, cx, cy + 8, 22, kWhite, gfx::Align::center);
        }
        ui::text(list, f.semibold, wait > 0 ? std::string(T("You can share in ", "Puoi condividere tra ")) + std::to_string(wait / 60) + ":" + (wait % 60 < 10 ? "0" : "") + std::to_string(wait % 60)
                                            : std::string(T("You can share now", "Puoi condividere ora")), cb.x + 140, cb.y + 50, 22, kWhite);
        ui::paragraph(list, f.regular, T("One upload every 2 minutes, so the free space lasts for everyone.", "Un invio ogni 2 minuti, cosi' lo spazio gratuito basta a tutti."), cb.x + 140, cb.y + 82, 17, 350, 24, kWhite.with_alpha(0.6f), 2);
        const Rect mb{rx, s.y + 204, rw, 210};
        sc_panel(list, mb, 24);
        ui::text(list, f.semibold, T("Today", "Oggi"), mb.x + 22, mb.y + 38, 20, kWhite.with_alpha(0.85f));
        sc_bar(list, mb.x + 22, mb.y + 52, rw - 44, al.day_files_max ? static_cast<double>(al.day_files) / al.day_files_max : 0.0, true);
        ui::text(list, f.regular, std::to_string(al.day_files) + T(" of ", " di ") + std::to_string(al.day_files_max) + T(" files", " file"), mb.x + 22, mb.y + 92, 17, kWhite.with_alpha(0.65f));
        ui::text(list, f.regular, sc_size(al.day_bytes) + T(" of ", " di ") + sc_size(al.day_bytes_max), mb.x + rw - 22, mb.y + 92, 17, kWhite.with_alpha(0.65f), gfx::Align::right);
        ui::text(list, f.semibold, sc_room_.name, mb.x + 22, mb.y + 136, 20, kWhite.with_alpha(0.85f));
        sc_bar(list, mb.x + 22, mb.y + 150, rw - 44, al.room_bytes_max ? static_cast<double>(al.room_bytes) / al.room_bytes_max : 0.0, false);
        ui::text(list, f.regular, sc_size(al.room_bytes) + T(" of ", " di ") + sc_size(al.room_bytes_max), mb.x + 22, mb.y + 190, 17, kWhite.with_alpha(0.65f));
        ui::text(list, f.regular, std::string(T("expires in ", "scade tra ")) + std::to_string(al.ttl_days) + T(" days", " giorni"), mb.x + rw - 22, mb.y + 190, 17, kWhite.with_alpha(0.65f), gfx::Align::right);
        const bool blocked = !al.can && !al.reason.empty();
        const Rect cta{rx, s.y + 432, rw, 66};
        list.rounded_rect(cta, 33, wait > 0 || blocked || n == 0 ? kWhite.with_alpha(0.08f) : sc_col(0x12c2a3));
        const std::string ct = blocked ? sc_err(al.reason) : wait > 0 ? std::string(T("Share in ", "Condividi tra ")) + std::to_string(wait / 60) + ":" + (wait % 60 < 10 ? "0" : "") + std::to_string(wait % 60)
                             : std::string(T("Share", "Condividi"));
        if (!blocked) sc_btn(list, ui::Button::cross, cta.x + 24, cta.cy(), 34);
        ui::text(list, f.semibold, bp_fit(f.semibold, ct, 21, rw - 100), cta.x + (blocked ? 24.0f : 72.0f), cta.y + 42, 21, wait > 0 || blocked || n == 0 ? kWhite.with_alpha(0.75f) : sc_col(0x03241d));
        const char *rules[5] = {T("At most 4 MB per file (compressed)", "Al massimo 4 MB per file (compresso)"), T("10 files and 20 MB a day", "10 file e 20 MB al giorno"),
                                T("One upload every 2 minutes", "Un invio ogni 2 minuti"), T("Expires after 30 days unless an admin pins it", "Scade dopo 30 giorni se nessun admin lo fissa"),
                                T("The same file is reused, never uploaded twice", "Lo stesso file si riusa, mai caricato due volte")};
        for (int i = 0; i < 5; ++i)
        {
            list.circle(rx + 8, s.y + 538 + i * 34.0f, 4, sc_col(0x12c2a3));
            ui::text(list, f.regular, rules[i], rx + 24, s.y + 545 + i * 34.0f, 17, kWhite.with_alpha(0.55f));
        }
        ui::text(list, f.regular, std::string(T("Goes to ", "Va in ")) + sc_room_.name + (sc_room_.global ? T(", for everyone", ", per tutti") : T(", for its members", ", per i suoi membri")), rx, s.y + 740, 19, kWhite.with_alpha(0.75f));
    }
    void sc_draw_card(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        psplay::social::Card c;
        { std::lock_guard<std::mutex> lk(sc_mx_); c = sc_other_; }
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020a0e, 0.72f));
        const Rect r{580, 130, 760, 800};
        list.shadow(r, 34, 50, Color::rgb(0x000000, 0.55f));
        list.gradient_rect(r, 34, sc_col(0x0f3a40), sc_col(0x1b1846));
        list.bordered_rect(r, 34, Color::rgb(0x000000, 0.0f), 1.5f, kWhite.with_alpha(0.1f));
        if (c.name.empty()) { ui::text(list, f.regular, T("Loading...", "Caricamento..."), r.cx(), r.cy(), 26, kWhite.with_alpha(0.6f), gfx::Align::center); return; }
        bp_avatar(list, r.x + 52 + 90, r.y + 52 + 90, 90, c.name, c.avatar_v > 0 ? psplay::social::avatar_url(c.id, c.avatar_v) : std::string(), c.online);
        sc_title(list, c.name, r.x + 52, r.y + 330, 80, kWhite, 660);
        const std::string st = c.online ? (!c.activity.empty() ? c.activity : !c.status.empty() ? c.status : std::string("online")) : std::string("offline");
        ui::text(list, f.regular, bp_fit(f.regular, st, 22, 660), r.x + 52, r.y + 372, 22, c.online ? sc_col(0x7fe6d3) : kWhite.with_alpha(0.5f));
        if (!c.bio.empty()) ui::paragraph(list, f.regular, c.bio, r.x + 52, r.y + 424, 22, 656, 32, kWhite.with_alpha(0.8f), 3);
        const int nums[4] = {c.friends, c.rooms, c.messages, c.shares};
        const char *labels[4] = {T("friends", "amici"), T("rooms", "stanze"), T("messages", "messaggi"), T("files", "file")};
        for (int i = 0; i < 4; ++i)
        {
            const Rect b{r.x + 52 + i * 168.0f, r.y + 560, 156, 100};
            list.rounded_rect(b, 20, Color::rgb(0x000000, 0.25f));
            ui::text(list, sc_tf(), std::to_string(nums[i]), b.x + 16, b.y + 60, 50, kWhite, gfx::Align::left, 1.0f);
            ui::text(list, f.regular, labels[i], b.x + 16, b.y + 86, 17, kWhite.with_alpha(0.65f));
        }
        const std::string me = psplay::social::user_id();
        if (c.id != me)
        {
            const char *t = c.is_friend ? T("Message", "Messaggio") : T("Add as a friend", "Aggiungi agli amici");
            const float w = sc_w(f.semibold, t, 21) + 80;
            list.rounded_rect({r.x + 52, r.y + 700, w, 60}, 30, kWhite);
            sc_btn(list, ui::Button::cross, r.x + 66, r.y + 730, 30);
            ui::text(list, f.semibold, t, r.x + 108, r.y + 738, 21, sc_col(0x05121a));
            list.rounded_rect({r.x + 66 + w, r.y + 700, 180, 60}, 30, kWhite.with_alpha(0.12f));
            sc_btn(list, ui::Button::options, r.x + 80 + w, r.y + 730, 30);
            ui::text(list, f.semibold, T("More", "Altro"), r.x + 126 + w, r.y + 738, 21, kWhite);
        }
    }
    void sc_draw_menu(gfx::DrawList &list) const
    {
        const ui::Fonts &f = context_.fonts;
        list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x020a0e, 0.45f));
        const Rect p{1280, 0, 640, 1080};
        list.gradient_rect_h({p.x - 40, 0, 40, 1080}, 0, Color::rgb(0x000000, 0.0f), Color::rgb(0x000000, 0.35f));
        list.rounded_rect(p, 0, sc_col(0x0b1f27, 0.98f));
        ui::text(list, f.semibold, bp_fit(f.semibold, sc_menu_title_, 30, 540), p.x + 48, 120, 30, kWhite);
        const int n = static_cast<int>(sc_menu_items_.size());
        const int off = std::max(0, std::min(sc_menu_sel_ - 8, n - 9));
        float y = 160;
        for (int i = off; i < n && i < off + 9; ++i)
        {
            const auto &it = sc_menu_items_[static_cast<std::size_t>(i)];
            const bool foc = i == sc_menu_sel_, info = it.action.empty();
            const float h = it.sub.empty() ? 70.0f : 88.0f;
            if (foc && !info) list.rounded_rect({p.x + 32, y, p.w - 64, h - 8}, 18, kWhite);
            const Color tc = foc && !info ? sc_col(0x05121a) : it.danger ? sc_col(0xff8a8a) : info ? kWhite.with_alpha(0.55f) : kWhite;
            ui::text(list, foc && !info ? f.semibold : f.regular, bp_fit(f.regular, it.label, 23, p.w - 120), p.x + 56, y + (it.sub.empty() ? 40.0f : 36.0f), 23, tc);
            if (!it.sub.empty()) ui::text(list, f.regular, bp_fit(f.regular, it.sub, 17, p.w - 120), p.x + 56, y + 64, 17, foc && !info ? sc_col(0x05121a, 0.7f) : kWhite.with_alpha(0.5f));
            y += h;
        }
        if (n > off + 9) ui::text(list, f.semibold, "\xE2\x80\xA6", p.x + p.w / 2, y + 30, 30, kWhite.with_alpha(0.5f), gfx::Align::center);
    }
    void sc_draw(gfx::DrawList &list) const
    {
        sc_backdrop(list);
        sc_topbar(list);
        if (sc_room_open_)
        {
            sc_room_head(list);
            if (sc_tab_ == kScChat) sc_draw_chat(list);
            else if (sc_tab_ == kScFiles) sc_draw_files(list);
            else if (sc_tab_ == kScMembers) sc_draw_members(list);
            else sc_draw_info(list);
        }
        else if (sc_sec_ == kScLobby) sc_draw_lobby(list);
        else if (sc_sec_ == kScRooms) sc_draw_rooms(list);
        else if (sc_sec_ == kScNews) sc_draw_news(list);
        else if (sc_sec_ == kScFriends) sc_draw_friends(list);
        else sc_draw_profile(list);
        if (sc_share_) sc_draw_share(list);
        if (sc_card_open_) sc_draw_card(list);
        if (sc_menu_) sc_draw_menu(list);
        if (!sc_note_shown_.empty() && clock_ - sc_note_t_ < 4.5f)
        {
            const ui::Fonts &f = context_.fonts;
            const std::string t = bp_fit(f.semibold, sc_note_shown_, 22, 1300);
            const float w = sc_w(f.semibold, t, 22) + 64;
            list.rounded_rect({960 - w / 2, 924, w, 54}, 27, Color::rgb(0x000000, 0.78f));
            ui::text(list, f.semibold, t, 960, 959, 22, kWhite, gfx::Align::center);
        }
        bp_note(list);
        bp_menu_draw(list);
    }

    // ================= input =================
    void sc_on_show()
    {   // the page shows again (opened, back from the grid's screens or the TV view): fresh data
        sc_menu_ = false;
        sc_share_ = false;
        sc_card_open_ = false;
        sc_base_t_ = clock_;
        sc_load_base();
        if (sc_sec_ == kScRooms) sc_load_disc();
        if (sc_sec_ == kScNews) sc_load_news();
        if (sc_sec_ == kScFriends || sc_sec_ == kScProfile) sc_load_friends();
        if (sc_sec_ == kScProfile) sc_load_profile();
        if (sc_room_open_) { sc_poll_t_ = clock_; sc_load_room(1 | 2 | 4 | 8); }
    }
    void sc_enter_section(int s, app::Feedback &feedback)
    {
        sc_sec_ = (s + kScCount) % kScCount;
        sc_zone_ = 0;
        if (sc_sec_ == kScRooms) sc_load_disc();
        else if (sc_sec_ == kScNews) { sc_nsel_ = 0; sc_posel_ = 0; sc_load_news(); }
        else if (sc_sec_ == kScFriends) sc_load_friends();
        else if (sc_sec_ == kScProfile) { sc_load_profile(); sc_load_friends(); }
        else sc_load_base();
        feedback.play(audio::Cue::focus, 0.9f);
    }
    // News: read now means read (the list keeps its highlights until it is read again)
    void sc_mark_news_read()
    {
        std::thread([this] { psplay::log::thread_enter("social_c"); psplay::social::notifications_read(); sc_reload_base_ = true; }).detach();
    }
    static bool sc_nav(const InputFrame &in, Direction d) { return in.nav == d; }
    template <typename F> static void sc_step(int &sel, int n, int d, F &&on_move)
    {
        const int s = std::clamp(sel + d, 0, std::max(0, n - 1));
        if (s != sel) { sel = s; on_move(); }
    }
    // the Options menu of what is focused, page by page
    std::vector<ScItem> sc_friend_menu(const std::string &uid, const std::string &name, bool friend_now) const
    {
        std::vector<ScItem> v;
        if (friend_now) v.push_back({T("Message", "Messaggio"), "", "dm:" + uid + ":" + name});
        else v.push_back({T("Add as a friend", "Aggiungi agli amici"), "", "fradd:" + uid});
        v.push_back({T("Profile", "Profilo"), "", "prof:" + uid});
        if (friend_now) v.push_back({T("Invite to a room", "Invita in una stanza"), "", "inv:" + uid});
        if (friend_now) v.push_back({T("Remove from friends", "Rimuovi dagli amici"), "", "frrm:" + uid, true});
        v.push_back({T("Block", "Blocca"), T("They can't write to you or see you online", "Non possono scriverti ne' vederti online"), "block:" + uid, true});
        v.push_back({T("Report", "Segnala"), "", "report:" + uid + ":0", true});
        return v;
    }
    std::vector<ScItem> sc_message_menu(const psplay::social::RMsg &m) const
    {
        std::vector<ScItem> v;
        const std::string me = psplay::social::user_id();
        const bool mine = m.uid == me;
        const int rank = sc_rank(sc_my_role());
        const std::string id = std::to_string(m.id);
        if (sc_room_.mod)
        {   // b100: a moderator reading a room: read only, the moderation actions
            if (!m.share_id.empty()) v.push_back({std::string(T("Download ", "Scarica ")) + m.share_title, "", "fget:" + m.share_id});
            v.push_back({std::string(T("Profile of ", "Profilo di ")) + m.user, "", "prof:" + m.uid});
            v.push_back({T("Moderation: delete the message", "Moderazione: elimina il messaggio"), "", "mdel:" + id, true});
            return v;
        }
        if (mine && !sc_room_.global)
        {   // b100: read receipts
            std::vector<psplay::social::Seen> seen;
            { std::lock_guard<std::mutex> lk(sc_mx_); if (sc_seen_gid_ == sc_room_.gid) seen = sc_seen_; }
            std::string who;
            for (const auto &s : seen) if (s.last >= m.id) who += (who.empty() ? "" : ", ") + s.name;
            v.push_back({who.empty() ? std::string(T("Not seen yet", "Non ancora visto")) : std::string(T("Seen by: ", "Visto da: ")) + who, "", ""});
        }
        v.push_back({T("Reply", "Rispondi"), "", "reply:" + id + ":" + m.user});
        v.push_back({T("Heart", "Cuore"), T("Reaction", "Reazione"), "react:" + id + ":heart"});
        v.push_back({T("Star", "Stella"), T("Reaction", "Reazione"), "react:" + id + ":star"});
        v.push_back({T("Thumbs up", "Pollice in su"), T("Reaction", "Reazione"), "react:" + id + ":up"});
        v.push_back({T("Laugh", "Risata"), T("Reaction", "Reazione"), "react:" + id + ":laugh"});
        if (!m.share_id.empty()) v.push_back({std::string(T("Download ", "Scarica ")) + m.share_title, "", "fget:" + m.share_id});
        if (!mine) v.push_back({std::string(T("Mention ", "Menziona ")) + m.user, "", "mention:" + m.user});
        if (!mine) v.push_back({std::string(T("Profile of ", "Profilo di ")) + m.user, "", "prof:" + m.uid});
        if (!sc_room_.global && !sc_room_.dm && rank >= 2)
        {
            long long pinned = 0;
            { std::lock_guard<std::mutex> lk(sc_mx_); pinned = sc_info_.pinned_id; }
            v.push_back(pinned == m.id ? ScItem{T("Unpin the message", "Togli il messaggio fissato"), "", "pin:0"} : ScItem{T("Pin the message", "Fissa il messaggio"), "", "pin:" + id});
        }
        v.push_back({T("Share a file", "Condividi un file"), "", "share"});
        if (mine || rank >= 2) v.push_back({T("Delete the message", "Elimina il messaggio"), "", "mdel:" + id, true});
        if (!mine) v.push_back({T("Report", "Segnala"), "", "report:" + m.uid + ":" + id, true});
        for (auto &it : sc_chat_items(sc_room_)) v.push_back(it);   // b100: this chat: mute, delete for me
        return v;
    }
    // b100: mute / delete for me, for a chat (its key: "global" or the room id)
    std::vector<ScItem> sc_chat_items(const ScChat &c) const
    {
        std::vector<ScItem> v;
        if (c.mod) return v;
        const std::string key = c.global ? std::string("global") : c.gid;
        v.push_back(c.muted ? ScItem{T("Unmute this chat", "Riattiva questa chat"), T("It counts again in the badges", "Torna a contare nei contatori"), "cmute:" + key + ":0"}
                            : ScItem{T("Mute this chat", "Silenzia questa chat"), T("No badge and no notice for it", "Niente contatori e avvisi"), "cmute:" + key + ":1"});
        v.push_back({T("Delete this chat for me", "Elimina la chat per me"), T("Only for you: the others keep it", "Solo per te: gli altri la tengono"), "cclear:" + key, true});
        return v;
    }
    std::vector<ScItem> sc_member_menu(const psplay::social::Member &m) const
    {
        std::vector<ScItem> v;
        const std::string me = psplay::social::user_id();
        bool fr = false;
        { std::lock_guard<std::mutex> lk(sc_mx_); for (const auto &p : sc_people_) fr = fr || (p.id == m.id && p.state == "friend"); }
        v.push_back({T("Profile", "Profilo"), "", "prof:" + m.id});
        if (m.id == me) return v;
        v.push_back(fr ? ScItem{T("Message", "Messaggio"), "", "dm:" + m.id + ":" + m.name} : ScItem{T("Add as a friend", "Aggiungi agli amici"), "", "fradd:" + m.id});
        const int my = sc_rank(sc_my_role()), them = sc_rank(m.role);
        if (my > them)
        {
            if (my >= 4 && them <= 2) v.push_back({T("Make admin", "Rendi admin"), T("Manages the room and its members", "Gestisce stanza e membri"), "mact:" + m.id + ":admin"});
            if (my >= 3 && them == 1) v.push_back({T("Make moderator", "Rendi moderatore"), T("Mutes, removes, pins", "Silenzia, rimuove, fissa"), "mact:" + m.id + ":mod"});
            if (them >= 2) v.push_back({T("Make member", "Rendi membro"), "", "mact:" + m.id + ":member"});
            if (m.muted_until.empty())
            {
                v.push_back({T("Mute for 1 hour", "Silenzia per 1 ora"), "", "mact:" + m.id + ":mute:60"});
                v.push_back({T("Mute for 1 day", "Silenzia per 1 giorno"), "", "mact:" + m.id + ":mute:1440"});
            }
            else v.push_back({T("Unmute", "Riattiva"), "", "mact:" + m.id + ":unmute"});
            v.push_back({T("Remove from the room", "Rimuovi dalla stanza"), "", "mact:" + m.id + ":remove", true});
            if (my >= 3) v.push_back({T("Block in the room", "Blocca nella stanza"), T("Removed, and can't join again", "Rimosso, e non puo' rientrare"), "mact:" + m.id + ":ban", true});
        }
        v.push_back({T("Report", "Segnala"), "", "report:" + m.id + ":0", true});
        return v;
    }
    std::vector<ScItem> sc_file_menu(const psplay::social::RFile &fl) const
    {
        std::vector<ScItem> v;
        const int rank = sc_rank(sc_my_role());
        v.push_back({T("Download and import", "Scarica e importa"), sc_kind_name(fl.kind) + "  \xC2\xB7  " + sc_size(fl.size), "fget:" + fl.id});
        if (rank >= 2 || (sc_room_.global && sc_prefs_role_mod()))
            v.push_back(fl.pinned ? ScItem{T("Unpin", "Togli dai fissati"), T("It will expire in 30 days", "Scadra' tra 30 giorni"), "fpin:" + fl.id + ":0"}
                                  : ScItem{T("Pin", "Fissa"), T("It won't expire", "Non scadra'"), "fpin:" + fl.id + ":1"});
        v.push_back({T("Share a file", "Condividi un file"), "", "share"});
        if (fl.mine || rank >= 2) v.push_back({T("Delete the file", "Elimina il file"), "", "fdel:" + fl.id, true});
        if (!fl.mine) v.push_back({std::string(T("Report ", "Segnala ")) + fl.owner_name, "", "report:" + fl.owner + ":0", true});
        return v;
    }
    bool sc_prefs_role_mod() const { std::lock_guard<std::mutex> lk(sc_mx_); return sc_prefs_.role == "mod" || sc_prefs_.role == "admin"; }

    void sc_menu_update(const InputFrame &input, app::Feedback &feedback)
    {
        const int n = static_cast<int>(sc_menu_items_.size());
        auto skip = [&](int d) {
            int s = sc_menu_sel_;
            for (int k = 0; k < n; ++k)
            {
                s += d;
                if (s < 0 || s >= n) return;
                if (!sc_menu_items_[static_cast<std::size_t>(s)].action.empty()) { sc_menu_sel_ = s; feedback.play(audio::Cue::focus, 0.7f); return; }
            }
        };
        if (sc_nav(input, Direction::up)) skip(-1);
        if (sc_nav(input, Direction::down)) skip(1);
        if (input.is_pressed(Action::back) || input.is_pressed(Action::menu)) { sc_menu_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        if (input.is_pressed(Action::confirm) && sc_menu_sel_ < n)
        {
            const ScItem it = sc_menu_items_[static_cast<std::size_t>(sc_menu_sel_)];
            if (it.action.empty()) return;
            sc_menu_ = false;
            feedback.play(audio::Cue::select, 0.8f);
            if (it.action != "close") sc_exec(it.action, feedback);
        }
    }
    void sc_share_update(const InputFrame &input, app::Feedback &feedback)
    {
        if (input.is_pressed(Action::back)) { sc_share_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            sc_share_kind_ = (sc_share_kind_ + (input.is_pressed(Action::page_next) ? 1 : 4)) % 5;
            sc_share_sel_ = 0;
            { std::lock_guard<std::mutex> lk(sc_mx_); sc_cands_.clear(); }
            sc_scan(sc_share_kind_);
            feedback.play(audio::Cue::focus, 0.8f);
            return;
        }
        int n = 0;
        { std::lock_guard<std::mutex> lk(sc_mx_); n = static_cast<int>(sc_cands_.size()); }
        if (sc_nav(input, Direction::up)) sc_step(sc_share_sel_, n, -1, [&] { feedback.play(audio::Cue::focus, 0.7f); });
        if (sc_nav(input, Direction::down)) sc_step(sc_share_sel_, n, 1, [&] { feedback.play(audio::Cue::focus, 0.7f); });
        if (input.is_pressed(Action::confirm) && n > 0) sc_share_go(feedback);
    }
    void sc_card_update(const InputFrame &input, app::Feedback &feedback)
    {
        psplay::social::Card c;
        { std::lock_guard<std::mutex> lk(sc_mx_); c = sc_other_; }
        if (input.is_pressed(Action::back)) { sc_card_open_ = false; page_ate_back_ = true; feedback.play(audio::Cue::modal_close, 0.8f); return; }
        if (c.name.empty() || c.id == psplay::social::user_id()) return;
        if (input.is_pressed(Action::confirm)) { sc_card_open_ = false; sc_exec(c.is_friend ? "dm:" + c.id + ":" + c.name : "fradd:" + c.id, feedback); return; }
        if (input.is_pressed(Action::menu)) sc_menu_open(c.name, sc_friend_menu(c.id, c.name, c.is_friend), feedback);
    }

    void sc_room_update(const InputFrame &input, app::Feedback &feedback)
    {
        const int ntabs = sc_room_.global || sc_room_.dm ? 2 : 4;
        if (input.is_pressed(Action::back)) { sc_close_room(); page_ate_back_ = true; feedback.play(audio::Cue::back, 0.8f); return; }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            sc_tab_ = (sc_tab_ + (input.is_pressed(Action::page_next) ? 1 : ntabs - 1)) % ntabs;
            sc_poll_t_ = -100.0f;
            if (sc_tab_ == kScFiles) sc_load_room(4 | 8);
            if (sc_tab_ == kScMembers || sc_tab_ == kScInfo) sc_load_room(1);
            feedback.play(audio::Cue::focus, 0.9f);
            return;
        }
        auto mv = [&] { feedback.play(audio::Cue::focus, 0.7f); };
        if (sc_tab_ == kScChat)
        {
            const std::vector<psplay::social::RMsg> msgs = sc_msgs_copy();
            const int n = static_cast<int>(msgs.size());
            if (sc_room_.mod && (input.is_pressed(Action::north) || (input.is_pressed(Action::confirm) && n > 0 && msgs[static_cast<std::size_t>(n - 1 - std::clamp(sc_msel_, 0, n - 1))].share_id.empty())))
            { sc_note(T("Moderation view: read only", "Vista di moderazione: sola lettura")); feedback.play(audio::Cue::error, 0.6f); return; }   // b100
            if (input.is_pressed(Action::north)) { sc_exec("write", feedback); return; }
            if (n == 0 && !sc_room_.mod) { if (input.is_pressed(Action::menu)) { std::vector<ScItem> v{{T("Write", "Scrivi"), "", "write"}, {T("Share a file", "Condividi un file"), "", "share"}}; for (auto &it : sc_chat_items(sc_room_)) v.push_back(it); sc_menu_open(sc_room_.name, std::move(v), feedback); } return; }
            if (n == 0) return;
            if (false) { if (input.is_pressed(Action::menu)) sc_menu_open(sc_room_.name, {{T("Write", "Scrivi"), "", "write"}, {T("Share a file", "Condividi un file"), "", "share"}}, feedback); return; }
            if (sc_nav(input, Direction::up)) sc_step(sc_msel_, n, 1, mv);     // older
            if (sc_nav(input, Direction::down)) sc_step(sc_msel_, n, -1, mv);  // newer
            const auto &m = msgs[static_cast<std::size_t>(n - 1 - std::clamp(sc_msel_, 0, n - 1))];
            if (input.is_pressed(Action::confirm)) { sc_exec(!m.share_id.empty() ? "fget:" + m.share_id : "reply:" + std::to_string(m.id) + ":" + m.user, feedback); return; }
            if (input.is_pressed(Action::menu)) sc_menu_open(m.user + ": " + m.body, sc_message_menu(m), feedback);
            return;
        }
        if (sc_tab_ == kScFiles)
        {
            std::vector<psplay::social::RFile> files;
            { std::lock_guard<std::mutex> lk(sc_mx_); files = sc_files_; }
            const int n = static_cast<int>(files.size());
            if (input.is_pressed(Action::north)) { if (sc_room_.mod) { sc_note(T("Moderation view: read only", "Vista di moderazione: sola lettura")); return; } sc_share_open(feedback); return; }
            if (input.is_pressed(Action::jump_prev) || input.is_pressed(Action::jump_next))
            {
                static const char *ks[6] = {"", "save", "cheats", "theme", "screenshot", "settings"};
                int cur = 0;
                { std::lock_guard<std::mutex> lk(sc_mx_); for (int i = 0; i < 6; ++i) if (sc_file_kind_ == ks[i]) cur = i; }
                cur = (cur + (input.is_pressed(Action::jump_next) ? 1 : 5)) % 6;
                sc_exec(std::string("fkind:") + ks[cur], feedback);
                feedback.play(audio::Cue::focus, 0.8f);
                return;
            }
            if (sc_nav(input, Direction::up)) sc_step(sc_filesel_, n, -1, mv);
            if (sc_nav(input, Direction::down)) sc_step(sc_filesel_, n, 1, mv);
            if (n == 0) { if (input.is_pressed(Action::menu) || input.is_pressed(Action::confirm)) sc_share_open(feedback); return; }
            const auto &fl = files[static_cast<std::size_t>(std::clamp(sc_filesel_, 0, n - 1))];
            if (input.is_pressed(Action::confirm)) { sc_exec("fget:" + fl.id, feedback); feedback.play(audio::Cue::select, 0.8f); return; }
            if (input.is_pressed(Action::menu)) sc_menu_open(fl.title, sc_file_menu(fl), feedback);
            return;
        }
        if (sc_tab_ == kScMembers)
        {
            std::vector<psplay::social::Member> mem;
            { std::lock_guard<std::mutex> lk(sc_mx_); mem = sc_members_; }
            const int n = static_cast<int>(mem.size());
            if (input.is_pressed(Action::north)) { sc_exec("rinvite", feedback); return; }
            if (sc_nav(input, Direction::up)) sc_step(sc_memsel_, n, -1, mv);
            if (sc_nav(input, Direction::down)) sc_step(sc_memsel_, n, 1, mv);
            if (n == 0) return;
            const auto &m = mem[static_cast<std::size_t>(std::clamp(sc_memsel_, 0, n - 1))];
            if (input.is_pressed(Action::confirm)) { sc_open_card(m.id); feedback.play(audio::Cue::open, 0.8f); return; }
            if (input.is_pressed(Action::menu)) sc_menu_open(m.name, sc_member_menu(m), feedback);
            return;
        }
        // Info
        const std::vector<ScItem> rows = sc_info_rows();
        const int n = static_cast<int>(rows.size());
        if (sc_nav(input, Direction::up)) sc_step(sc_infosel_, n, -1, mv);
        if (sc_nav(input, Direction::down)) sc_step(sc_infosel_, n, 1, mv);
        if (input.is_pressed(Action::north)) { sc_exec("rinvite", feedback); return; }
        if (input.is_pressed(Action::confirm) && n > 0)
        {
            const auto &it = rows[static_cast<std::size_t>(std::clamp(sc_infosel_, 0, n - 1))];
            if (!it.action.empty()) { feedback.play(audio::Cue::select, 0.8f); sc_exec(it.action, feedback); }
            return;
        }
        if (input.is_pressed(Action::menu))
        {
            std::vector<ScItem> v;
            for (const auto &r : rows) if (!r.action.empty()) v.push_back({r.label, r.sub, r.action, r.danger});
            sc_menu_open(sc_room_.name, std::move(v), feedback);
        }
    }

    void sc_update(const InputFrame &input, app::Feedback &feedback)
    {
        // what the workers left: a note, a room to open, a menu (the comments)
        bool open = false;
        ScChat want;
        std::vector<ScItem> pend;
        std::string pend_t;
        {
            std::lock_guard<std::mutex> lk(sc_mx_);
            if (!sc_note_.empty()) { sc_note_shown_ = sc_note_; sc_note_t_ = clock_; sc_note_.clear(); }
            if (sc_want_on_) { want = sc_want_; sc_want_on_ = false; open = true; }
            if (!sc_pending_menu_.empty()) { pend.swap(sc_pending_menu_); pend_t = sc_pending_title_; }
        }
        if (open) { sc_menu_ = false; sc_card_open_ = false; sc_share_ = false; sc_open_room(want); }
        if (!pend.empty()) sc_menu_open(pend_t, std::move(pend), feedback);
        // reloads asked by the workers, and the polling
        if (sc_reload_base_.load() || clock_ - sc_base_t_ > 30.0f) { if (sc_busy_base_.load() == 0) { sc_reload_base_ = false; sc_base_t_ = clock_; sc_load_base(); } }
        if (sc_reload_news_.exchange(false)) sc_load_news();
        if (sc_reload_friends_.exchange(false)) sc_load_friends();
        if (sc_reload_profile_.exchange(false)) sc_load_profile();
        if (sc_reload_disc_.exchange(false)) sc_load_disc();
        if (sc_room_open_)
        {
            const float every = sc_tab_ == kScChat ? 5.0f : 20.0f;
            if ((sc_reload_room_.load() || clock_ - sc_poll_t_ > every) && sc_busy_room_.load() == 0)
            {
                sc_reload_room_ = false;
                sc_poll_t_ = clock_;
                sc_load_room(sc_tab_ == kScChat ? 2 : sc_tab_ == kScFiles ? (4 | 8) : 1);
            }
            if (sc_reload_info_.exchange(false)) sc_load_room(1);
        }
        if (clock_ - sc_pres_t_ > 60.0f)
        {   // "online" and what this console is doing, once a minute while Social is open
            sc_pres_t_ = clock_;
            const std::string act = sc_activity_now();
            std::thread([act] { psplay::log::thread_enter("social_c"); psplay::social::touch_presence(act); }).detach();
        }
        if (sc_menu_) { sc_menu_update(input, feedback); return; }
        if (sc_share_) { sc_share_update(input, feedback); return; }
        if (sc_card_open_) { sc_card_update(input, feedback); return; }
        if (sc_room_open_) { sc_room_update(input, feedback); return; }
        if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
        {
            if (sc_sec_ == kScNews) sc_mark_news_read();
            sc_enter_section(sc_sec_ + (input.is_pressed(Action::page_next) ? 1 : -1), feedback);
            return;
        }
        auto mv = [&] { feedback.play(audio::Cue::focus, 0.7f); };
        if (sc_sec_ == kScLobby)
        {
            std::vector<psplay::social::LobbyFriend> lob;
            std::vector<ScChat> chats;
            { std::lock_guard<std::mutex> lk(sc_mx_); lob = sc_lobby_; chats = sc_chats_; }
            if (input.is_pressed(Action::north)) { sc_exec("status", feedback); return; }
            if (sc_zone_ == 0 && lob.empty()) sc_zone_ = 1;
            if (sc_zone_ == 0)
            {
                if (sc_nav(input, Direction::left)) sc_step(sc_fsel_, static_cast<int>(lob.size()), -1, mv);
                if (sc_nav(input, Direction::right)) sc_step(sc_fsel_, static_cast<int>(lob.size()), 1, mv);
                if (sc_nav(input, Direction::down)) { sc_zone_ = 1; mv(); return; }
                const auto &p = lob[static_cast<std::size_t>(std::clamp(sc_fsel_, 0, static_cast<int>(lob.size()) - 1))];
                if (input.is_pressed(Action::confirm)) { sc_exec("dm:" + p.id + ":" + p.name, feedback); feedback.play(audio::Cue::select, 0.8f); return; }
                if (input.is_pressed(Action::menu)) sc_menu_open(p.name, sc_friend_menu(p.id, p.name, true), feedback);
                return;
            }
            const int n = static_cast<int>(chats.size());
            if (sc_nav(input, Direction::left)) sc_step(sc_lrsel_, n, -1, mv);
            if (sc_nav(input, Direction::right)) sc_step(sc_lrsel_, n, 1, mv);
            if (sc_nav(input, Direction::up) && !lob.empty()) { sc_zone_ = 0; mv(); return; }
            if (n == 0) return;
            const ScChat &c = chats[static_cast<std::size_t>(std::clamp(sc_lrsel_, 0, n - 1))];
            if (input.is_pressed(Action::confirm)) { sc_open_room(c); feedback.play(audio::Cue::open, 0.8f); return; }
            if (input.is_pressed(Action::menu))
            {
                std::vector<ScItem> v{{T("Open", "Apri"), "", std::string("open:") + (c.global ? "global" : c.gid)}};
                if (c.dm) v.push_back({std::string(T("Profile of ", "Profilo di ")) + c.name, "", "prof:" + c.dm_uid});
                if (!c.global && !c.dm) { v.push_back({T("Leave the room", "Esci dalla stanza"), "", "leave:" + c.gid, true}); }
                for (auto &it : sc_chat_items(c)) v.push_back(it);   // b100
                v.push_back({T("Your status", "Il tuo stato"), "", "status"});
                sc_menu_open(c.name, std::move(v), feedback);
            }
            return;
        }
        if (sc_sec_ == kScRooms)
        {
            std::vector<ScChat> mine;
            std::vector<psplay::social::Room> disc;
            {
                std::lock_guard<std::mutex> lk(sc_mx_);
                for (const auto &c : sc_chats_) if (!c.global && !c.dm) mine.push_back(c);
                disc = sc_disc_;
            }
            if (input.is_pressed(Action::north)) { sc_exec("rsearch", feedback); return; }
            if (input.is_pressed(Action::jump_prev) || input.is_pressed(Action::jump_next))
            {
                static const char *cats[7] = {"", "help", "retro", "homebrew", "film", "music", "other"};
                int cur = 0;
                for (int i = 0; i < 7; ++i) if (sc_cat_ == cats[i]) cur = i;
                cur = (cur + (input.is_pressed(Action::jump_next) ? 1 : 6)) % 7;
                sc_exec(std::string("rcat:") + cats[cur], feedback);
                feedback.play(audio::Cue::focus, 0.8f);
                return;
            }
            const std::vector<ScItem> tail{{T("Create a room", "Crea una stanza"), "", "mkroom"}, {T("Join with a code", "Entra con un codice"), "", "joincode"}, {T("Search a room", "Cerca una stanza"), "", "rsearch"}};
            if (sc_zone_ == 0)
            {
                const int n = static_cast<int>(mine.size()) + 2;
                if (sc_nav(input, Direction::left)) sc_step(sc_mysel_, n, -1, mv);
                if (sc_nav(input, Direction::right)) sc_step(sc_mysel_, n, 1, mv);
                if (sc_nav(input, Direction::down) && !disc.empty()) { sc_zone_ = 1; mv(); return; }
                const int i = std::clamp(sc_mysel_, 0, n - 1);
                if (input.is_pressed(Action::confirm))
                {
                    feedback.play(audio::Cue::select, 0.8f);
                    if (i < static_cast<int>(mine.size())) sc_open_room(mine[static_cast<std::size_t>(i)]);
                    else sc_exec(i == static_cast<int>(mine.size()) ? "mkroom" : "joincode", feedback);
                    return;
                }
                if (input.is_pressed(Action::menu))
                {
                    std::vector<ScItem> v;
                    if (i < static_cast<int>(mine.size()))
                    {
                        const auto &c = mine[static_cast<std::size_t>(i)];
                        v.push_back({T("Open", "Apri"), "", "open:" + c.gid});
                        v.push_back({T("Leave the room", "Esci dalla stanza"), "", "leave:" + c.gid, true});
                        for (auto &it : sc_chat_items(c)) v.push_back(it);   // b100
                    }
                    for (const auto &t : tail) v.push_back(t);
                    sc_menu_open(i < static_cast<int>(mine.size()) ? mine[static_cast<std::size_t>(i)].name : std::string(T("Rooms", "Stanze")), std::move(v), feedback);
                }
                return;
            }
            const int n = static_cast<int>(disc.size());
            if (n == 0) { sc_zone_ = 0; return; }
            if (sc_nav(input, Direction::left) && sc_dsel_ % 3 > 0) sc_step(sc_dsel_, n, -1, mv);
            if (sc_nav(input, Direction::right) && sc_dsel_ % 3 < 2) sc_step(sc_dsel_, n, 1, mv);
            if (sc_nav(input, Direction::down)) sc_step(sc_dsel_, n, 3, mv);
            if (sc_nav(input, Direction::up)) { if (sc_dsel_ < 3) { sc_zone_ = 0; mv(); return; } sc_step(sc_dsel_, n, -3, mv); }
            const auto &d = disc[static_cast<std::size_t>(std::clamp(sc_dsel_, 0, n - 1))];
            if (input.is_pressed(Action::confirm))
            {
                feedback.play(audio::Cue::select, 0.8f);
                bool have = false;
                for (const auto &c : mine) if (c.gid == d.id) { sc_open_room(c); have = true; }
                if (!have) sc_exec("join:" + d.id, feedback);
                return;
            }
            if (input.is_pressed(Action::menu))
            {
                std::vector<ScItem> v{{d.member ? T("Open", "Apri") : T("Join", "Entra"), d.desc, "join:" + d.id}};
                for (const auto &t : tail) v.push_back(t);
                sc_menu_open(d.name, std::move(v), feedback);
            }
            return;
        }
        if (sc_sec_ == kScNews)
        {
            std::vector<psplay::social::Notif> ns;
            std::vector<psplay::social::Post> ps;
            { std::lock_guard<std::mutex> lk(sc_mx_); ns = sc_notifs_; ps = sc_posts_; }
            if (input.is_pressed(Action::north)) { sc_exec("post", feedback); return; }
            if (sc_nav(input, Direction::right) && sc_zone_ == 0 && !ps.empty()) { sc_zone_ = 1; mv(); return; }
            if (sc_nav(input, Direction::left) && sc_zone_ == 1 && !ns.empty()) { sc_zone_ = 0; mv(); return; }
            if (sc_zone_ == 0 && ns.empty() && !ps.empty()) sc_zone_ = 1;
            if (sc_zone_ == 0)
            {
                const int n = static_cast<int>(ns.size());
                if (sc_nav(input, Direction::up)) sc_step(sc_nsel_, n, -1, mv);
                if (sc_nav(input, Direction::down)) sc_step(sc_nsel_, n, 1, mv);
                if (n == 0) return;
                const auto &x = ns[static_cast<std::size_t>(std::clamp(sc_nsel_, 0, n - 1))];
                std::string primary;
                std::vector<ScItem> v;
                if (x.kind == "friend_request")
                {
                    primary = "fracc:" + x.actor;
                    v = {{T("Accept", "Accetta"), "", primary}, {T("Decline", "Rifiuta"), "", "frrej:" + x.actor}, {T("Profile", "Profilo"), "", "prof:" + x.actor}, {T("Block", "Blocca"), "", "block:" + x.actor, true}};
                }
                else if (x.kind == "room_invite")
                {
                    primary = "join:" + x.group_id;
                    v = {{T("Join the room", "Entra nella stanza"), x.group_name, primary}, {T("Ignore", "Ignora"), "", "close"}};
                }
                else if (!x.group_id.empty() || x.kind == "mention" || x.kind == "reply")
                {
                    primary = std::string("open:") + (x.group_id.empty() ? "global" : x.group_id);
                    v = {{T("Open the room", "Apri la stanza"), x.group_name, primary}};
                }
                else if (x.post_id)
                {
                    primary = "pcmts:" + std::to_string(x.post_id);
                    v = {{T("Read the comments", "Leggi i commenti"), "", primary}};
                }
                if (!x.actor.empty() && x.kind != "friend_request") v.push_back({std::string(T("Profile of ", "Profilo di ")) + x.actor_name, "", "prof:" + x.actor});
                if (input.is_pressed(Action::confirm) && !primary.empty())
                {
                    feedback.play(audio::Cue::select, 0.8f);
                    if (primary.compare(0, 5, "open:") == 0 && !x.group_id.empty())
                    {   // a room not in my list (yet): open it by id
                        ScChat c; c.gid = x.group_id; c.name = x.group_name.empty() ? std::string(T("Room", "Stanza")) : x.group_name;
                        bool have = false;
                        { std::lock_guard<std::mutex> lk(sc_mx_); for (const auto &k : sc_chats_) if (k.gid == x.group_id) { c = k; have = true; } }
                        (void)have;
                        sc_open_room(c);
                        if (x.kind == "share_expiring") { sc_tab_ = kScFiles; sc_load_room(4 | 8); }
                        if (x.kind == "group_join") { sc_tab_ = kScMembers; sc_load_room(1); }
                    }
                    else sc_exec(primary, feedback);
                    return;
                }
                if (input.is_pressed(Action::menu))
                {
                    v.push_back({T("Mark all as read", "Segna tutte come lette"), "", "nread"});
                    sc_menu_open(sb_notif_text(x), std::move(v), feedback);
                }
                return;
            }
            const int n = static_cast<int>(ps.size());
            if (sc_nav(input, Direction::up)) sc_step(sc_posel_, n, -1, mv);
            if (sc_nav(input, Direction::down)) sc_step(sc_posel_, n, 1, mv);
            if (n == 0) return;
            const auto &p = ps[static_cast<std::size_t>(std::clamp(sc_posel_, 0, n - 1))];
            if (input.is_pressed(Action::confirm)) { sc_exec("plike:" + std::to_string(p.id), feedback); return; }
            if (input.is_pressed(Action::menu))
            {
                std::vector<ScItem> v{{p.liked ? T("Remove the like", "Togli il mi piace") : T("Like", "Mi piace"), "", "plike:" + std::to_string(p.id)},
                                      {T("Comment", "Commenta"), "", "pcom:" + std::to_string(p.id)},
                                      {T("Read the comments", "Leggi i commenti"), std::to_string(p.comments), "pcmts:" + std::to_string(p.id)}};
                if (!p.mine) v.push_back({std::string(T("Profile of ", "Profilo di ")) + p.name, "", "prof:" + p.uid});
                if (p.mine) v.push_back({T("Delete the post", "Elimina il post"), "", "pdel:" + std::to_string(p.id), true});
                else v.push_back({T("Report", "Segnala"), "", "report:" + p.uid + ":0", true});
                sc_menu_open(p.name, std::move(v), feedback);
            }
            return;
        }
        if (sc_sec_ == kScFriends)
        {
            if (input.is_pressed(Action::north)) { sc_exec("frname", feedback); return; }
            const std::vector<ScRow> left = sc_friend_rows(false), right = sc_friend_rows(true);
            auto fix = [](const std::vector<ScRow> &rows, int &sel, int d) {   // the next row that is not a header
                int s = sel;
                for (std::size_t k = 0; k < rows.size(); ++k)
                {
                    s += d;
                    if (s < 0 || s >= static_cast<int>(rows.size())) return false;
                    if (rows[static_cast<std::size_t>(s)].kind != 0) { sel = s; return true; }
                }
                return false;
            };
            std::vector<ScRow> const &rows = sc_zone_ == 0 ? left : right;
            int &sel = sc_zone_ == 0 ? sc_flsel_ : sc_frsel_;
            if (sel >= static_cast<int>(rows.size()) || rows[static_cast<std::size_t>(std::max(0, sel))].kind == 0) { sel = -1; if (!fix(rows, sel, 1)) sel = 0; }
            if (sc_nav(input, Direction::up) && fix(rows, sel, -1)) mv();
            if (sc_nav(input, Direction::down) && fix(rows, sel, 1)) mv();
            if (sc_nav(input, Direction::right) && sc_zone_ == 0) { sc_zone_ = 1; mv(); return; }
            if (sc_nav(input, Direction::left) && sc_zone_ == 1) { sc_zone_ = 0; mv(); return; }
            if (sel < 0 || sel >= static_cast<int>(rows.size())) return;
            const ScRow &r = rows[static_cast<std::size_t>(sel)];
            if (input.is_pressed(Action::confirm))
            {
                feedback.play(audio::Cue::select, 0.8f);
                if (r.kind == 1) sc_exec("fracc:" + r.id, feedback);
                else if (r.kind == 2) sc_exec("dm:" + r.id + ":" + r.name, feedback);
                else if (r.kind == 3) sc_open_card(r.id);
                else if (r.kind == 4) sc_exec("frname", feedback);
                else if (r.kind == 5) sc_exec("fradd:" + r.id, feedback);
                else if (r.kind == 6) sc_exec("blocks", feedback);
                else if (r.kind == 7) sc_exec("freqmenu", feedback);
                return;
            }
            if (input.is_pressed(Action::menu))
            {
                std::vector<ScItem> v;
                if (r.kind == 1) v = {{T("Accept", "Accetta"), "", "fracc:" + r.id}, {T("Decline", "Rifiuta"), "", "frrej:" + r.id}, {T("Profile", "Profilo"), "", "prof:" + r.id}, {T("Block", "Blocca"), "", "block:" + r.id, true}};
                else if (r.kind == 2) v = sc_friend_menu(r.id, r.name, true);
                else if (r.kind == 3) v = {{T("Cancel the request", "Annulla la richiesta"), "", "frrm:" + r.id}, {T("Profile", "Profilo"), "", "prof:" + r.id}};
                else if (r.kind == 5) v = sc_friend_menu(r.id, r.name, false);
                else v = {{T("Add a friend by name", "Aggiungi un amico per nome"), "", "frname"}, {T("Blocked users", "Utenti bloccati"), "", "blocks"}, {T("Who can ask for your friendship", "Chi puo' chiederti l'amicizia"), "", "freqmenu"}};
                sc_menu_open(r.name, std::move(v), feedback);
            }
            return;
        }
        // Profile
        const std::vector<ScItem> rows = sc_profile_rows();
        const int n = static_cast<int>(rows.size());
        if (sc_nav(input, Direction::up)) sc_step(sc_prsel_, n, -1, mv);
        if (sc_nav(input, Direction::down)) sc_step(sc_prsel_, n, 1, mv);
        if (input.is_pressed(Action::north)) { sc_exec("status", feedback); return; }
        if (input.is_pressed(Action::confirm) && n > 0) { feedback.play(audio::Cue::select, 0.8f); sc_exec(rows[static_cast<std::size_t>(std::clamp(sc_prsel_, 0, n - 1))].action, feedback); return; }
        if (input.is_pressed(Action::menu)) sc_menu_open(T("Your profile", "Il tuo profilo"), rows, feedback);
    }

    void sc_hints(std::vector<ui::Hint> &h) const
    {
        using B = ui::Button;
        auto add = [&](B b, const char *t, B second = B::none) { h.push_back(ui::Hint{b, t, second}); };
        if (sc_menu_) { add(B::dpad, T("Move", "Muovi")); add(B::cross, T("Confirm", "Conferma")); add(B::circle, T("Close", "Chiudi")); return; }
        if (sc_share_) { add(B::l1, T("Type", "Tipo"), B::r1); add(B::cross, T("Share", "Condividi")); add(B::circle, T("Cancel", "Annulla")); return; }
        if (sc_card_open_) { add(B::cross, T("Message / Add", "Messaggio / Aggiungi")); add(B::options, T("More", "Altro")); add(B::circle, T("Close", "Chiudi")); return; }
        if (sc_room_open_)
        {
            add(B::l1, T("Tabs", "Schede"), B::r1);
            if (sc_tab_ == kScChat) { add(B::cross, T("Reply / Download", "Rispondi / Scarica")); add(B::triangle, T("Write", "Scrivi")); }
            else if (sc_tab_ == kScFiles) { add(B::cross, T("Download", "Scarica")); add(B::triangle, T("Share", "Condividi")); add(B::l2, T("Type", "Tipo"), B::r2); }
            else if (sc_tab_ == kScMembers) { add(B::cross, T("Profile", "Profilo")); add(B::triangle, T("Invite", "Invita")); }
            else { add(B::cross, T("Change", "Cambia")); add(B::triangle, T("Invite", "Invita")); }
            add(B::options, T("More", "Altro"));
            add(B::circle, T("Back", "Indietro"));
            return;
        }
        add(B::l1, T("Sections", "Sezioni"), B::r1);
        if (sc_sec_ == kScLobby) { add(B::cross, sc_zone_ == 0 ? T("Message", "Messaggio") : T("Open", "Apri")); add(B::triangle, T("Your status", "Il tuo stato")); }
        else if (sc_sec_ == kScRooms) { add(B::cross, sc_zone_ == 0 ? T("Open", "Apri") : T("Join", "Entra")); add(B::triangle, T("Search", "Cerca")); add(B::l2, T("Category", "Categoria"), B::r2); }
        else if (sc_sec_ == kScNews) { add(B::cross, sc_zone_ == 0 ? T("Open", "Apri") : T("Like", "Mi piace")); add(B::triangle, T("New post", "Nuovo post")); }
        else if (sc_sec_ == kScFriends) { add(B::cross, T("Choose", "Scegli")); add(B::triangle, T("Add by name", "Aggiungi per nome")); }
        else { add(B::cross, T("Change", "Cambia")); add(B::triangle, T("Your status", "Il tuo stato")); }
        add(B::options, T("More", "Altro"));
    }
    // outside the page: "online" and what PS Play is doing, every 90 s (only with Social on for this account)
    void sc_global_tick()
    {
        if (bp_kind() == 1 || clock_ - sc_gpres_t_ < 90.0f) return;
        sc_gpres_t_ = clock_;
        if (!psplay::social::signed_in()) return;
        bool on = false;
        { std::lock_guard<std::mutex> lk(bp_mx_); on = sb_status_ok_ && sb_status_.can_social; }
        if (!on) return;
        const std::string act = sc_activity_now();
        std::thread([act] { psplay::log::thread_enter("social_c"); psplay::social::touch_presence(act); }).detach();
    }
