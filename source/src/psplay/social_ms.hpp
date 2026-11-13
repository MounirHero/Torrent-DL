// PS Play v1.005 b40 - PS Play Social screens, as a service of the generic grid (kind "social"): the sign-in page,
// keyboard, lists and notes of the other services are reused. Registration: "socsignup:search" / "soclogin:search" open
// the full-screen form (MsField in psplay.cpp: username + masked password, separator \x1f); age is asked next.
// Chat is a list refreshed when opened, after sending, and with "Refresh" (polling while open: free-plan friendly).
#pragma once
#include <dirent.h>
#include <set>
#include <sys/stat.h>
#include "social.hpp"

namespace psplay
{
namespace ms
{
inline const char *kSocialSkip = "/data/ps_play/config/social_skip.txt";

inline bool social_list(const std::string &node, std::vector<Item> &out, std::string &err)
{
    namespace S = psplay::social;
    static bool loaded = false;
    if (!loaded) { loaded = true; S::load(); }
    // b43: every row with an id is NAVIGABLE (folder): in the service grid Cross on a non-folder row means "play it", so
    // "I am 16 or older", "Not now", "Sign out"... did nothing and no account was ever created. Info rows have no id.
    auto act = [&](const std::string &id, const std::string &title, const std::string &sub = std::string(), bool folder = true) {
        Item it; it.id = id; it.title = title; it.sub = sub; it.folder = folder && !id.empty(); out.push_back(std::move(it));
    };
    auto split2 = [](const std::string &v, std::string &a, std::string &b) {
        const std::size_t p = v.find('\x1f');
        a = p == std::string::npos ? v : v.substr(0, p);
        b = p == std::string::npos ? "" : v.substr(p + 1);
    };
    auto root = [&]() -> bool { std::vector<Item> r; std::string e; const bool ok = social_list("", r, e); for (auto &x : r) out.push_back(std::move(x)); return ok; };

    // ------------------------------------------------ home
    if (node.empty())
    {
        if (!S::signed_in())
        {
            act("soc:signup", L("Create your PS Play Social account"), L("A username and a password - no e-mail needed"));   // b43: one page
            act("soc:login", L("Sign in"), L("You already have an account"));
            act("soc:skip", L("Not now"), L("Use PS Play without an account - sign up later from the Social tile"));
            act("soc:rules", L("Community rules and privacy"), L("Read before signing up"), true);
            return true;
        }
        act("soc:chat:", L("Global chat"), L("Everyone on PS Play Social"), true);
        act("soc:groups", L("My groups"), "", true);
        act("soc:pubgroups", L("Public groups"), L("Groups anyone can join"), true);
        act("socgroup:search", L("Create a group"), L("Private: friends join with its invite code"));
        act("soccode:search", L("Join a group with a code"), "");
        act("soc:cloud", L("Cloud backup"), L("Your settings and applied cheats - private to you"), true);
        act("soc:rules", L("Community rules and privacy"), "", true);
        act("soc:signout", L("Sign out"), S::username());
        act("soc:delete", L("Delete my account"), L("Removes your account and everything you saved or shared"));
        return true;
    }
    if (node == "soc:rules")
    {
        for (const char *l : {L("Respect everyone: no insults, threats, harassment or hate."),
                              L("No piracy: share saves, cheats, themes and settings only - never games or copyrighted files."),
                              L("No personal data: do not post addresses, phone numbers or private photos - yours or others'."),
                              L("Chat, groups and sharing are for users aged 16 or over. Under 16: cloud backup only."),
                              L("Report anything wrong: moderators review reports and can remove content or suspend accounts."),
                              L("For moderation and against piracy, moderators can read the content of groups and private chats."),
                              L("Privacy: PS Play Social stores your username, your messages and what you save or share, on servers in the EU."),
                              L("You can delete your account at any time: everything is removed from the server."),
                              L("Messages are deleted after 30 days."),
                              L("For moderation and against piracy, moderators can read the content of rooms and private chats.")})
            act("", l);
        return true;
    }
    if (node == "soc:signup" || node == "soc:login")   // b43: PS Play's full-screen sign-in page (all fields on ONE page + QR)
    {
        Item it;
        it.id = node == "soc:signup" ? "socsignup:search" : "soclogin:search";
        it.type = "LoginPage";
        it.title = node == "soc:signup" ? L("Create your PS Play Social account") : L("Sign in to PS Play Social");
        it.sub = node == "soc:signup" ? L("Usernames are unique. By creating the account you accept the community rules (Social > Community rules and privacy).")
                                      : L("Your username and your password. The sign-in stays saved on this console.");
        out.push_back(std::move(it));
        return true;
    }
    if (node == "soc:skip")
    {
        if (FILE *f = std::fopen(kSocialSkip, "wb")) { std::fputs("1\n", f); std::fclose(f); }
        act("", L("OK - PS Play Social is in the Social tile on the Home whenever you want it"));
        return true;
    }

    // ------------------------------------------------ account
    if (node.rfind("socsignup:q:", 0) == 0)   // b43: ONE page - username, password and age together, then the account
    {
        std::string u, rest, p, age_s; split2(node.substr(12), u, rest); split2(rest, p, age_s);
        if (!S::valid_username(u)) { err = L("Username: 3-20 letters, numbers or _"); return false; }
        if (p.size() < 8) { err = L("Password: at least 8 characters"); return false; }
        int age = 0;
        for (char ch : age_s) if (ch >= '0' && ch <= '9') age = age * 10 + (ch - '0'); else if (ch != ' ') { age = -1; break; }
        if (age <= 0 || age > 120) { err = L("Age: write your age in years"); return false; }
        if (age < 13) { err = L("PS Play Social needs you to be at least 13"); return false; }
        if (!S::sign_up(u, p, age >= 16, err)) return false;   // age >= 16: chat, groups, sharing; 13-15: cloud backup only
        return root();
    }
    if (node.rfind("soc:su1:", 0) == 0 || node.rfind("soc:su0:", 0) == 0)
    {
        std::string u, p; split2(node.substr(8), u, p);
        if (!S::sign_up(u, p, node[6] == '1', err)) return false;
        return root();
    }
    if (node.rfind("soclogin:q:", 0) == 0)
    {
        std::string u, p; split2(node.substr(11), u, p);
        if (!S::sign_in(u, p, err)) return false;
        return root();
    }
    if (node == "soc:signout") { S::sign_out(); return root(); }
    if (node == "soc:delete")
    {
        act("soc:delete:yes", L("Yes, delete my account and everything in it"), L("This cannot be undone"));
        return true;
    }
    if (node == "soc:delete:yes") { if (!S::delete_account_all(err)) return false; return root(); }   // b96: the files first (Storage API), then the rows
    if (!S::signed_in()) { err = L("Sign in to PS Play Social first"); return false; }

    // ------------------------------------------------ chat (soc:chat:<group id or empty = global>)
    if (node.rfind("soc:chat:", 0) == 0)
    {
        const std::string gid = node.substr(9);
        std::set<std::string> blocked;
        {
            std::string b, e;
            if (S::rest("GET", "blocks?select=blocked", "", b, e) == 200)
                if (cJSON *a = cJSON_Parse(b.c_str())) { const cJSON *x = nullptr; cJSON_ArrayForEach(x, a) blocked.insert(S::jstr(x, "blocked")); cJSON_Delete(a); }
        }
        act("socmsg:" + gid + ":search", L("Write a message"), gid.empty() ? L("To everyone") : L("To this group"));
        act(node, L("Refresh"), "");
        std::vector<S::Msg> msgs;
        if (!S::chat_since(gid, 0, msgs, err)) return false;
        if (msgs.empty()) act("", L("No messages yet - write the first one"));
        for (auto it = msgs.rbegin(); it != msgs.rend(); ++it)   // newest at the top
        {
            if (blocked.count(it->user_id)) continue;
            const std::string when = it->at.size() >= 16 ? it->at.substr(11, 5) + "  " + it->at.substr(8, 2) + "/" + it->at.substr(5, 2) : it->at;
            act("socm:" + std::to_string(it->id) + ":" + it->user_id, it->user + ":  " + it->body, when);
        }
        return true;
    }
    if (node.rfind("socmsg:", 0) == 0)
    {
        const std::size_t q = node.find(":q:");
        if (q == std::string::npos) { err = "bad node"; return false; }
        const std::string gid = node.substr(7, q - 7), text = node.substr(q + 3);
        if (!text.empty() && !S::chat_send(gid, text, err)) return false;
        return social_list("soc:chat:" + gid, out, err);
    }
    if (node.rfind("socm:", 0) == 0)   // a message: report it / block its author
    {
        const std::string rest = node.substr(5);
        const std::size_t c = rest.find(':');
        if (c == std::string::npos) { err = "bad node"; return false; }
        const std::string id = rest.substr(0, c), uid = rest.substr(c + 1);
        act("soc:rep:" + id + ":" + uid, L("Report this message"), L("A moderator will review it"));
        act("soc:blk:" + uid, L("Block this user"), L("You will not see their messages any more"));
        return true;
    }
    if (node.rfind("soc:rep:", 0) == 0)
    {
        const std::string rest = node.substr(8);
        const std::size_t c = rest.find(':');
        if (!S::report("reported from PS Play", std::atoll(rest.substr(0, c).c_str()), c == std::string::npos ? "" : rest.substr(c + 1), err)) return false;
        act("", L("Reported - thank you"));
        return true;
    }
    if (node.rfind("soc:blk:", 0) == 0)
    {
        if (!S::block(node.substr(8), err)) return false;
        act("", L("Blocked - their messages are hidden"));
        return true;
    }

    // ------------------------------------------------ groups
    if (node == "soc:groups")
    {
        std::vector<S::Group> g;
        if (!S::my_groups(g, err)) return false;
        if (g.empty()) act("", L("You are not in any group yet"));
        for (const auto &x : g)
            act("soc:chat:" + x.id, x.name, x.is_private ? std::string(L("Private - invite code: ")) + x.invite_code : L("Public"), true);
        return true;
    }
    if (node == "soc:pubgroups")
    {
        std::vector<S::Group> g;
        if (!S::public_groups(g, err)) return false;
        if (g.empty()) act("", L("No public group yet"));
        for (const auto &x : g) act("soc:pj:" + x.id, x.name, x.description.empty() ? L("Join") : x.description);
        return true;
    }
    if (node.rfind("soc:pj:", 0) == 0)
    {
        if (!S::group_join_public(node.substr(7), err)) return false;
        return social_list("soc:chat:" + node.substr(7), out, err);
    }
    if (node.rfind("socgroup:q:", 0) == 0)
    {
        std::string id;
        if (!S::group_create(node.substr(11), true, id, err)) return false;
        return social_list("soc:groups", out, err);
    }
    if (node.rfind("soccode:q:", 0) == 0)
    {
        if (!S::group_join_code(node.substr(10), err)) return false;
        return social_list("soc:groups", out, err);
    }

    // ------------------------------------------------ cloud backup (private)
    if (node == "soc:cloud")
    {
        act("soc:cloud:up", L("Back up now"), L("Settings and applied cheats"));
        std::vector<S::CloudFile> f;
        if (!S::cloud_list(f, err)) return false;
        for (const auto &x : f)
            act("soc:cget:" + x.kind + "|" + x.name, std::string(L("Restore: ")) + x.name,
                x.kind + "  \xC2\xB7  " + std::to_string((x.size + 1023) / 1024) + " KB  \xC2\xB7  " + x.updated.substr(0, 10));
        return true;
    }
    if (node == "soc:cloud:up")
    {
        int n = 0, skipped = 0;
        auto put_dir = [&](const char *dir, const char *kind, std::initializer_list<const char *> exts) {
            DIR *d = opendir(dir);
            if (!d) return;
            while (dirent *e = readdir(d))
            {
                const std::string nm = e->d_name;
                if (nm.empty() || nm[0] == '.' || nm == "social.json" || nm == "social_skip.txt") continue;   // never the key or the session
                bool want = false;
                for (const char *x : exts) { const std::string s = x; if (nm.size() > s.size() && nm.compare(nm.size() - s.size(), s.size(), s) == 0) want = true; }
                if (!want) continue;
                const std::string path = std::string(dir) + "/" + nm;
                struct stat st;
                if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > (1 << 20)) { ++skipped; continue; }
                std::string data;
                if (FILE *f = std::fopen(path.c_str(), "rb")) { char b[8192]; std::size_t r; while ((r = std::fread(b, 1, sizeof b, f)) > 0) data.append(b, r); std::fclose(f); }
                if (data.find("enc1:") != std::string::npos) { ++skipped; continue; }   // sealed with THIS console's key: useless elsewhere
                std::string e2;
                if (S::cloud_put(kind, nm, data, e2)) ++n; else { ++skipped; if (err.empty()) err = e2; }
            }
            closedir(d);
        };
        put_dir("/data/ps_play/config", "settings", {".txt", ".json", ".cfg", ".ini"});
        put_dir("/data/ps_play/cheats/active", "cheats", {".pct", ".json"});
        if (!n && !err.empty()) return false;
        err.clear();
        act("soc:cloud", std::to_string(n) + L(" files saved in your cloud space"),
            skipped ? std::to_string(skipped) + L(" skipped (passwords and keys stay on this console)") : std::string(), true);
        return true;
    }
    if (node.rfind("soc:cget:", 0) == 0)
    {
        const std::string v = node.substr(9);
        const std::size_t bar = v.find('|');
        if (bar == std::string::npos) { err = "bad node"; return false; }
        const std::string kind = v.substr(0, bar), name = v.substr(bar + 1);
        if (name.find('/') != std::string::npos || name.find("..") != std::string::npos) { err = "bad name"; return false; }
        std::string data;
        if (!S::cloud_get(kind, name, data, err)) return false;
        const std::string dir = kind == "cheats" ? "/data/ps_play/cheats/active" : "/data/ps_play/config";
        const std::string path = dir + "/" + name;
        FILE *f = std::fopen((path + ".tmp").c_str(), "wb");
        const bool ok = f && std::fwrite(data.data(), 1, data.size(), f) == data.size();
        if (f) std::fclose(f);
        if (!ok || std::rename((path + ".tmp").c_str(), path.c_str()) != 0) { ::unlink((path + ".tmp").c_str()); err = L("cannot write the file"); return false; }
        act("soc:cloud", std::string(L("Restored: ")) + name, L("Restart PS Play to apply settings"), true);
        return true;
    }
    err = "unknown node";
    return false;
}
} // namespace ms
} // namespace psplay
