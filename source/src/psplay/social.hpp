// PS Play v1.005 b40 - PS Play Social: the client of the project's Supabase backend (docs/social/supabase_schema.sql).
// Account (username + password; the e-mail is derived, confirmation is off on the project), the user's private cloud
// space, the global chat and group chats, groups, sharing, reports and blocks. Security lives on the SERVER (Row Level
// Security in the schema): the publishable key below is public by design. Tokens are stored sealed (secret.hpp) and are
// added to the log scrubber. Chat is read by polling while it is open (no extra service, free plan friendly).
#pragma once
#include <cstdio>
#include <cctype>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include "ppcore/cJSON.h"
#include "apireq.hpp"
#include "secret.hpp"
#include "plog.hpp"
#include "mbedtls/sha256.h"
#include <zlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>

namespace psplay
{
namespace social
{
inline const char *kUrl = "https://pqqzrlanoasnpivmniiz.supabase.co";
inline const char *kKey = "sb_publishable_NrpgqUC7EIdcAGIj3LiSFQ_6bQXTRDA";
inline const char *kFile = "/data/ps_play/config/social.json";

struct Session
{
    std::string access, refresh, user_id, username;
    long long expires_at = 0;
    bool ok() const { return !access.empty() && !user_id.empty(); }
};
inline std::mutex &mx() { static std::mutex m; return m; }
inline Session &cur() { static Session s; return s; }

inline std::string jstr(const cJSON *o, const char *k) { const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k); return cJSON_IsString(v) ? v->valuestring : ""; }
inline std::string jesc(const std::string &s)
{
    std::string o;
    for (unsigned char c : s)
    {
        if (c == '"' || c == '\\') { o += '\\'; o += static_cast<char>(c); }
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += static_cast<char>(c);
    }
    return o;
}
inline std::string urlq(const std::string &s)
{
    std::string o;
    for (unsigned char c : s)
    {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += static_cast<char>(c);
        else { char b[4]; std::snprintf(b, sizeof b, "%%%02X", c); o += b; }
    }
    return o;
}
// usernames are the account: 3-20 of A-Z a-z 0-9 _ (the schema checks the same)
inline bool valid_username(const std::string &u)
{
    if (u.size() < 3 || u.size() > 20) return false;
    for (unsigned char c : u) if (!(std::isalnum(c) || c == '_')) return false;
    return true;
}
inline std::string email_of(const std::string &username)
{
    std::string l;
    for (unsigned char c : username) l += static_cast<char>(std::tolower(c));
    return l + "@users.psplay.app";
}

// ---------------------------------------------------------------- the stored session (sealed)
inline void save_locked()
{
    const Session &s = cur();
    if (FILE *f = std::fopen(kFile, "wb"))
    {
        const std::string j = "{\"a\":\"" + jesc(secret::seal(s.access)) + "\",\"r\":\"" + jesc(secret::seal(s.refresh)) +
                              "\",\"u\":\"" + jesc(s.user_id) + "\",\"n\":\"" + jesc(s.username) + "\",\"e\":" + std::to_string(s.expires_at) + "}";
        std::fwrite(j.data(), 1, j.size(), f);
        std::fclose(f);
    }
}
inline void load()
{
    std::lock_guard<std::mutex> lk(mx());
    Session &s = cur();
    FILE *f = std::fopen(kFile, "rb");
    if (!f) return;
    std::string b; char buf[4096]; std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) b.append(buf, n);
    std::fclose(f);
    cJSON *j = cJSON_Parse(b.c_str());
    if (!j) return;
    s.access = secret::open(jstr(j, "a"));
    s.refresh = secret::open(jstr(j, "r"));
    s.user_id = jstr(j, "u");
    s.username = jstr(j, "n");
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(j, "e");
    s.expires_at = cJSON_IsNumber(e) ? static_cast<long long>(e->valuedouble) : 0;
    cJSON_Delete(j);
}
inline bool signed_in() { std::lock_guard<std::mutex> lk(mx()); return cur().ok(); }
inline std::string username() { std::lock_guard<std::mutex> lk(mx()); return cur().username; }

// take the tokens of an /auth/v1 answer
inline bool take(const std::string &body, std::string &err)
{
    cJSON *j = cJSON_Parse(body.c_str());
    if (!j) { err = "no answer from the server"; return false; }
    const std::string a = jstr(j, "access_token");
    if (a.empty())
    {
        const std::string m = jstr(j, "msg").empty() ? (jstr(j, "error_description").empty() ? jstr(j, "message") : jstr(j, "error_description")) : jstr(j, "msg");
        err = m.empty() ? std::string("the server refused") : m;
        cJSON_Delete(j);
        return false;
    }
    std::lock_guard<std::mutex> lk(mx());
    Session &s = cur();
    s.access = a;
    s.refresh = jstr(j, "refresh_token");
    const cJSON *ex = cJSON_GetObjectItemCaseSensitive(j, "expires_in");
    s.expires_at = static_cast<long long>(std::time(nullptr)) + (cJSON_IsNumber(ex) ? static_cast<long long>(ex->valuedouble) : 3600);
    const cJSON *u = cJSON_GetObjectItemCaseSensitive(j, "user");
    if (cJSON_IsObject(u))
    {
        s.user_id = jstr(u, "id");
        const cJSON *md = cJSON_GetObjectItemCaseSensitive(u, "user_metadata");
        if (cJSON_IsObject(md) && !jstr(md, "username").empty()) s.username = jstr(md, "username");
    }
    cJSON_Delete(j);
    log::add_secret(s.access.c_str());
    log::add_secret(s.refresh.c_str());
    save_locked();
    return s.ok();
}
inline std::string base_hdr() { return std::string("apikey: ") + kKey + "\r\nContent-Type: application/json\r\n"; }

// ---------------------------------------------------------------- account
// b43: is this username free? (RPC username_available, case-insensitive; the publishable key is enough). 1 free, 0 taken,
// -1 unknown (no answer: the sign-up itself still refuses a taken name)
inline int username_free(const std::string &user)
{
    std::string body;
    const int st = api_req("POST", std::string(kUrl) + "/rest/v1/rpc/username_available", base_hdr(), "{\"p_name\":\"" + jesc(user) + "\"}", body, 1 << 16);
    if (st != 200) return -1;
    return body.find("true") != std::string::npos ? 1 : body.find("false") != std::string::npos ? 0 : -1;
}
inline bool sign_up(const std::string &user, const std::string &pass, bool age_ok, std::string &err)
{
    if (!valid_username(user)) { err = "username: 3-20 letters, numbers or _"; return false; }
    if (pass.size() < 8) { err = "password: at least 8 characters"; return false; }
    if (username_free(user) == 0) { err = "Username already taken, choose another"; return false; }   // b43
    log::add_secret(pass.c_str());
    std::string body;
    const std::string j = "{\"email\":\"" + jesc(email_of(user)) + "\",\"password\":\"" + jesc(pass) +
                          "\",\"data\":{\"username\":\"" + jesc(user) + "\",\"age_ok\":" + (age_ok ? "true" : "false") + ",\"terms\":true}}";
    const int st = api_req("POST", std::string(kUrl) + "/auth/v1/signup", base_hdr(), j, body, 1 << 20);
    if (st == 422 || body.find("already") != std::string::npos) { err = "Username already taken, choose another"; return false; }
    if (st != 200) { if (!take(body, err) && err.empty()) err = "sign-up failed (HTTP " + std::to_string(st) + ")"; return cur().ok(); }
    if (!take(body, err)) { if (err.empty()) err = "account created: now sign in"; return false; }
    std::lock_guard<std::mutex> lk(mx());
    if (cur().username.empty()) { cur().username = user; save_locked(); }
    return true;
}
inline bool sign_in(const std::string &user, const std::string &pass, std::string &err)
{
    log::add_secret(pass.c_str());
    std::string body;
    const std::string j = "{\"email\":\"" + jesc(email_of(user)) + "\",\"password\":\"" + jesc(pass) + "\"}";
    const int st = api_req("POST", std::string(kUrl) + "/auth/v1/token?grant_type=password", base_hdr(), j, body, 1 << 20);
    if (st == 400) { err = "wrong username or password"; return false; }
    if (!take(body, err)) return false;
    std::lock_guard<std::mutex> lk(mx());
    if (cur().username.empty()) { cur().username = user; save_locked(); }
    return true;
}
inline bool refresh(std::string &err)
{
    std::string rt;
    { std::lock_guard<std::mutex> lk(mx()); rt = cur().refresh; }
    if (rt.empty()) { err = "sign in again"; return false; }
    std::string body;
    const int st = api_req("POST", std::string(kUrl) + "/auth/v1/token?grant_type=refresh_token", base_hdr(), "{\"refresh_token\":\"" + jesc(rt) + "\"}", body, 1 << 20);
    if (take(body, err)) return true;
    // b101: the server REVOKED this session (signed out everywhere, or the account's sessions were cleared): the refresh
    // token will never work again - drop it, so Social shows its sign-in instead of failing on every request. A network
    // failure (no answer, 5xx) keeps the session for the next try.
    if ((st == 400 || st == 401 || st == 403) && (body.find("refresh_token_not_found") != std::string::npos || body.find("Invalid Refresh Token") != std::string::npos ||
                                                  body.find("invalid_grant") != std::string::npos || body.find("session_not_found") != std::string::npos))
    {
        { std::lock_guard<std::mutex> lk(mx()); cur() = Session(); }
        std::remove(kFile);
        err = "session ended: sign in again";
    }
    return false;
}
// a valid access token, refreshed a minute before it expires
inline bool ensure(std::string &err)
{
    long long exp; bool ok;
    { std::lock_guard<std::mutex> lk(mx()); exp = cur().expires_at; ok = cur().ok(); }
    if (!ok) { err = "not signed in"; return false; }
    if (exp - static_cast<long long>(std::time(nullptr)) > 60) return true;
    return refresh(err);
}
inline void sign_out()
{
    std::string tok;
    { std::lock_guard<std::mutex> lk(mx()); tok = cur().access; cur() = Session(); }
    // b101: scope=local - only this console signs out (without it Supabase ends every session: the web site's too)
    if (!tok.empty()) { std::string b; api_req("POST", std::string(kUrl) + "/auth/v1/logout?scope=local", base_hdr() + "Authorization: Bearer " + tok + "\r\n", "", b, 1 << 16); }
    std::remove(kFile);
}
inline std::string auth_hdr()
{
    std::lock_guard<std::mutex> lk(mx());
    return base_hdr() + "Authorization: Bearer " + cur().access + "\r\n";
}

// ---------------------------------------------------------------- data API, functions, storage
inline int rest(const char *method, const std::string &path, const std::string &json, std::string &out, std::string &err,
                const std::string &prefer = "")
{
    if (!ensure(err)) return -1;
    out.clear();
    const int st = api_req(method, std::string(kUrl) + "/rest/v1/" + path, auth_hdr() + (prefer.empty() ? "" : "Prefer: " + prefer + "\r\n"), json, out, 8 << 20);
    if (st < 200 || st >= 300)
    {
        cJSON *j = cJSON_Parse(out.c_str());
        err = j ? jstr(j, "message") : "";
        if (j) cJSON_Delete(j);
        if (err.empty()) err = "HTTP " + std::to_string(st);
        PPL_W("social", "%s %.60s -> HTTP %d: %s", method, path.c_str(), st, err.c_str());   // b50: every failure in the log
    }
    return st;
}
inline int rpc(const std::string &fn, const std::string &json, std::string &out, std::string &err) { return rest("POST", "rpc/" + fn, json, out, err); }
inline bool upload(const std::string &bucket, const std::string &obj, const std::string &data, std::string &err)
{
    if (!ensure(err)) return false;
    std::string hdr = auth_hdr();
    const std::size_t ct = hdr.find("Content-Type: application/json\r\n");
    if (ct != std::string::npos) hdr.erase(ct, 32);
    hdr += "Content-Type: application/octet-stream\r\nx-upsert: true\r\n";
    std::string out;
    const int st = api_req("POST", std::string(kUrl) + "/storage/v1/object/" + bucket + "/" + obj, hdr, data, out, 1 << 20);
    if (st < 200 || st >= 300) { err = "upload HTTP " + std::to_string(st) + (out.empty() ? "" : ": " + out.substr(0, 120)); return false; }
    return true;
}
inline bool download(const std::string &bucket, const std::string &obj, std::string &data, std::string &err)
{
    if (!ensure(err)) return false;
    const int st = api_req("GET", std::string(kUrl) + "/storage/v1/object/authenticated/" + bucket + "/" + obj, auth_hdr(), "", data, 16 << 20);
    if (st != 200) { err = "download HTTP " + std::to_string(st); return false; }
    return true;
}

// ---------------------------------------------------------------- cloud space (private: settings, themes, cheats, backups)
struct CloudFile { std::string kind, name, updated; long long size = 0; };
inline bool cloud_put(const std::string &kind, const std::string &name, const std::string &data, std::string &err)
{
    std::string uid;
    { std::lock_guard<std::mutex> lk(mx()); uid = cur().user_id; }
    if (!upload("userdata", uid + "/" + kind + "/" + urlq(name), data, err)) return false;
    std::string out;
    const int st = rest("POST", "user_files?on_conflict=user_id,kind,name",
                        "{\"kind\":\"" + jesc(kind) + "\",\"name\":\"" + jesc(name) + "\",\"size\":" + std::to_string(data.size()) + "}",
                        out, err, "resolution=merge-duplicates");
    return st >= 200 && st < 300;
}
inline bool cloud_list(std::vector<CloudFile> &out, std::string &err)
{
    std::string body;
    if (rest("GET", "user_files?select=kind,name,size,updated_at&order=updated_at.desc", "", body, err) != 200) return false;
    cJSON *a = cJSON_Parse(body.c_str());
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a)
    {
        CloudFile f; f.kind = jstr(e, "kind"); f.name = jstr(e, "name"); f.updated = jstr(e, "updated_at");
        const cJSON *sz = cJSON_GetObjectItemCaseSensitive(e, "size"); f.size = cJSON_IsNumber(sz) ? static_cast<long long>(sz->valuedouble) : 0;
        out.push_back(f);
    }
    cJSON_Delete(a);
    return true;
}
inline bool cloud_get(const std::string &kind, const std::string &name, std::string &data, std::string &err)
{
    std::string uid;
    { std::lock_guard<std::mutex> lk(mx()); uid = cur().user_id; }
    return download("userdata", uid + "/" + kind + "/" + urlq(name), data, err);
}

// ---------------------------------------------------------------- chat (group_id empty = the global room)
struct Msg { long long id = 0; std::string user, user_id, body, at; };
inline bool chat_since(const std::string &group_id, long long after_id, std::vector<Msg> &out, std::string &err)
{
    // b100: no profiles(username) embed - the server has two links between messages and profiles and refuses it
    // ("more than one relationship was found"): the names come from one profiles query after
    std::string q = "messages?select=id,body,created_at,user_id&deleted=eq.false&order=id.desc&limit=50";
    q += group_id.empty() ? "&group_id=is.null" : "&group_id=eq." + urlq(group_id);
    if (after_id > 0) q += "&id=gt." + std::to_string(after_id);
    std::string body;
    if (rest("GET", q, "", body, err) != 200) return false;
    cJSON *a = cJSON_Parse(body.c_str());
    const cJSON *e = nullptr;
    std::vector<Msg> got;
    cJSON_ArrayForEach(e, a)
    {
        Msg m;
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(e, "id"); m.id = cJSON_IsNumber(id) ? static_cast<long long>(id->valuedouble) : 0;
        m.body = jstr(e, "body"); m.at = jstr(e, "created_at"); m.user_id = jstr(e, "user_id");
        m.user = "?";
        got.push_back(m);
    }
    cJSON_Delete(a);
    std::string ids;
    for (const Msg &m : got) if (!m.user_id.empty() && ids.find(m.user_id) == std::string::npos) ids += (ids.empty() ? "" : ",") + m.user_id;
    if (!ids.empty())
    {
        std::string pb, perr;
        if (rest("GET", "profiles?select=id,username&id=in.(" + ids + ")", "", pb, perr) == 200)
        {
            cJSON *pa = cJSON_Parse(pb.c_str());
            const cJSON *pe = nullptr;
            cJSON_ArrayForEach(pe, pa)
            {
                const std::string pid = jstr(pe, "id"), pn = jstr(pe, "username");
                for (Msg &m : got) if (m.user_id == pid) m.user = pn;
            }
            cJSON_Delete(pa);
        }
    }
    for (auto it = got.rbegin(); it != got.rend(); ++it) out.push_back(*it);   // oldest first
    return true;
}
inline bool chat_send(const std::string &group_id, const std::string &text, std::string &err)
{
    std::string out;
    const std::string j = "{\"body\":\"" + jesc(text.substr(0, 500)) + "\"" + (group_id.empty() ? "" : ",\"group_id\":\"" + jesc(group_id) + "\"") + "}";
    const int st = rest("POST", "messages", j, out, err);
    if (err.find("slow down") != std::string::npos) err = "slow down: too many messages";
    return st >= 200 && st < 300;
}

// ---------------------------------------------------------------- groups
struct Group { std::string id, name, description, invite_code, role; bool is_private = true; };
inline bool my_groups(std::vector<Group> &out, std::string &err)
{
    std::string body, uid;
    { std::lock_guard<std::mutex> lk(mx()); uid = cur().user_id; }
    // b47: only MY rows - the RLS shows every member of my groups, so a group with 3 members came back 3 times (with
    // another member's role)
    if (rest("GET", "group_members?select=role,groups(id,name,description,is_private,invite_code)&user_id=eq." + urlq(uid) + "&order=joined_at.desc", "", body, err) != 200) return false;
    cJSON *a = cJSON_Parse(body.c_str());
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a)
    {
        const cJSON *g = cJSON_GetObjectItemCaseSensitive(e, "groups");
        if (!cJSON_IsObject(g)) continue;
        Group x; x.id = jstr(g, "id"); x.name = jstr(g, "name"); x.description = jstr(g, "description"); x.invite_code = jstr(g, "invite_code");
        x.is_private = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(g, "is_private")); x.role = jstr(e, "role");
        out.push_back(x);
    }
    cJSON_Delete(a);
    return true;
}
inline bool public_groups(std::vector<Group> &out, std::string &err)
{
    std::string body;
    if (rest("GET", "groups?select=id,name,description,is_private&is_private=eq.false&order=created_at.desc&limit=100", "", body, err) != 200) return false;
    cJSON *a = cJSON_Parse(body.c_str());
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a) { Group x; x.id = jstr(e, "id"); x.name = jstr(e, "name"); x.description = jstr(e, "description"); x.is_private = false; out.push_back(x); }
    cJSON_Delete(a);
    return true;
}
inline bool group_create(const std::string &name, bool is_private, std::string &id, std::string &err)
{
    std::string out;
    {   // b50: group_create() on the server - a PRIVATE group failed before (row-level security on the returned row)
        const int rs = rpc("group_create", "{\"p_name\":\"" + jesc(name) + "\",\"p_private\":" + (is_private ? "true" : "false") + "}", out, err);
        if (rs == 200)
        {   // b98: a table (the scripts), an object or the bare id: all of them (one shape only = "failed" with no reason)
            cJSON *a = cJSON_Parse(out.c_str());
            if (cJSON_IsArray(a) && cJSON_GetArraySize(a) > 0) id = jstr(cJSON_GetArrayItem(a, 0), "id");
            else if (cJSON_IsObject(a)) id = jstr(a, "id");
            else if (cJSON_IsString(a) && a->valuestring) id = a->valuestring;
            cJSON_Delete(a);
            if (!id.empty()) return true;
            if (err.empty()) err = "the server did not give the new group's id";
        }
        if (rs != 404) { if (err.empty()) err = "HTTP " + std::to_string(rs); return false; }   // the function exists and refused: its reason is in err
        out.clear(); err.clear();      // an older server without it: the direct insert
    }
    const int st = rest("POST", "groups", "{\"name\":\"" + jesc(name) + "\",\"is_private\":" + (is_private ? "true" : "false") + "}", out, err, "return=representation");
    if (st < 200 || st >= 300) return false;
    cJSON *a = cJSON_Parse(out.c_str());
    if (cJSON_IsArray(a) && cJSON_GetArraySize(a) > 0) id = jstr(cJSON_GetArrayItem(a, 0), "id");
    cJSON_Delete(a);
    return !id.empty();
}
// b98: the photos of whoever writes (the global chat had no member list: everyone showed an initial)
inline bool avatar_versions(const std::vector<std::string> &uids, std::map<std::string, long long> &out, std::string &err)
{
    if (uids.empty()) return true;
    std::string q;
    for (const std::string &u : uids) { if (!q.empty()) q += ","; q += u; }
    std::string b;
    if (rest("GET", "profiles?select=id,avatar_v&id=in.(" + q + ")", "", b, err) != 200) return false;
    if (cJSON *a = cJSON_Parse(b.c_str()))
    {
        const cJSON *e = nullptr;
        cJSON_ArrayForEach(e, a)
        {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(e, "avatar_v");
            out[jstr(e, "id")] = cJSON_IsNumber(v) ? static_cast<long long>(v->valuedouble) : 0;
        }
        cJSON_Delete(a);
    }
    return true;
}
// b98: moderation. is_mod: profiles.role 'mod' or 'admin' on the server (the client had no moderation at all)
inline bool am_mod()
{
    std::string out, err;
    if (rpc("is_mod", "{}", out, err) != 200) return false;
    return out.find("true") != std::string::npos;
}
inline bool ban_user(const std::string &uid, int days, std::string &err)
{
    std::string out;
    const int st = rpc("ban_user", "{\"p_user\":\"" + uid + "\",\"p_days\":" + std::to_string(days) + "}", out, err);
    if (st >= 200 && st < 300) return true;
    if (err.empty()) err = "HTTP " + std::to_string(st);
    return false;
}
inline bool unban_user(const std::string &uid, std::string &err)   // docs/social/supabase_social_b98.sql
{
    std::string out;
    const int st = rpc("unban_user", "{\"p_user\":\"" + uid + "\"}", out, err);
    if (st >= 200 && st < 300) return true;
    if (st == 404) err = "unban_user is not on the server yet (docs/social/supabase_social_b98.sql)";
    else if (err.empty()) err = "HTTP " + std::to_string(st);
    return false;
}
inline bool set_dm_from(bool nobody, std::string &err)   // b100: docs/social/supabase_social_b100.sql
{
    std::string out;
    const int st = rpc("set_dm_from", std::string("{\"p\":\"") + (nobody ? "nobody" : "friends") + "\"}", out, err);
    if (st >= 200 && st < 300) return true;
    if (st == 404) err = "set_dm_from is not on the server yet (docs/social/supabase_social_b100.sql)";
    else if (err.empty()) err = "HTTP " + std::to_string(st);
    return false;
}
inline bool group_delete(const std::string &gid, std::string &err)   // docs/social/supabase_social_b98.sql
{
    std::string out;
    const int st = rpc("group_delete", "{\"p_group\":\"" + gid + "\"}", out, err);
    if (st >= 200 && st < 300) return true;
    if (st == 404) err = "group_delete is not on the server yet (docs/social/supabase_social_b98.sql)";
    else if (err.empty()) err = "HTTP " + std::to_string(st);
    return false;
}
// b47: the group id join_group answers (a JSON string) in *gid when asked
inline std::string json_uuid(const std::string &out) { std::string g = out; while (!g.empty() && (g.front() == '"' || g.front() == ' ')) g.erase(0, 1); while (!g.empty() && (g.back() == '"' || g.back() == ' ' || g.back() == '\n')) g.pop_back(); return g; }
inline bool group_join_code(const std::string &code, std::string &err, std::string *gid = nullptr)
{
    std::string out;
    std::string c;   // b50: letters and digits only, lower case (the server does the same)
    for (unsigned char ch : code) if (std::isalnum(ch)) c += static_cast<char>(std::tolower(ch));
    const int st = rpc("join_group", "{\"p_code\":\"" + jesc(c) + "\"}", out, err);
    if (st >= 200 && st < 300 && gid) *gid = json_uuid(out);
    return st >= 200 && st < 300;
}
inline bool group_join_public(const std::string &group_id, std::string &err)
{
    std::string out;
    const int st = rpc("join_group", "{\"p_group\":\"" + jesc(group_id) + "\"}", out, err);
    return st >= 200 && st < 300;
}
// ---- b47: private chats between two friends (docs/social/supabase_update_social_b47.sql): a private group of two with
// groups.is_dm; dm_open finds or makes it (friends only, never if one blocked the other), my_dms lists them with the other
// person. Absent on a server without the update: dm_open fails, my_dms fails (the page then shows no private chats)
struct Dm { std::string gid, uid, name; long long avatar_v = 0; bool online = false; };
inline bool dm_open(const std::string &user_id, std::string &gid, std::string &err)
{
    std::string out;
    const int st = rpc("dm_open", "{\"p_user\":\"" + jesc(user_id) + "\"}", out, err);
    if (st < 200 || st >= 300) return false;
    gid = json_uuid(out);
    return !gid.empty();
}
inline bool my_dms(std::vector<Dm> &out, std::string &err)
{
    std::string body;
    if (rpc("my_dms", "{}", body, err) != 200) return false;
    cJSON *a = cJSON_Parse(body.c_str());
    if (!cJSON_IsArray(a)) { cJSON_Delete(a); return false; }
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a)
    {
        Dm d;
        d.gid = jstr(e, "group_id"); d.uid = jstr(e, "user_id"); d.name = jstr(e, "username");
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(e, "avatar_v");
        d.avatar_v = cJSON_IsNumber(v) ? static_cast<long long>(v->valuedouble) : 0;
        d.online = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "online"));
        if (!d.gid.empty()) out.push_back(d);
    }
    cJSON_Delete(a);
    return true;
}

// ---------------------------------------------------------------- safety
inline bool report(const std::string &reason, long long message_id, const std::string &user_id, std::string &err)
{
    std::string out;
    std::string j = "{\"reason\":\"" + jesc(reason) + "\"";
    if (message_id > 0) j += ",\"message_id\":" + std::to_string(message_id);
    if (!user_id.empty()) j += ",\"target_user\":\"" + jesc(user_id) + "\"";
    j += "}";
    const int st = rest("POST", "reports", j, out, err);
    return st >= 200 && st < 300;
}
inline bool block(const std::string &user_id, std::string &err)
{
    std::string out;
    const int st = rest("POST", "blocks", "{\"blocked\":\"" + jesc(user_id) + "\"}", out, err, "resolution=ignore-duplicates");
    return st >= 200 && st < 300;
}
inline bool delete_account(std::string &err)
{
    std::string out;
    const int st = rpc("delete_my_account", "{}", out, err);
    if (st >= 200 && st < 300) { sign_out(); return true; }
    return false;
}

// ---------------------------------------------------------------- b46: search, leave a group, profile photo
struct Found { std::string id, name, sub; bool group = false; };
inline bool search(const std::string &q, std::vector<Found> &groups, std::vector<Found> &users, std::string &err)
{
    std::string pat;   // PostgREST ilike pattern, letters/digits/_ only (usernames and safe group names)
    for (unsigned char c : q) if (std::isalnum(c) || c == '_' || c == ' ') pat += static_cast<char>(c == ' ' ? '*' : c);
    if (pat.empty()) { err = "write a name"; return false; }
    std::string b;
    if (rest("GET", "groups?select=id,name,description&is_private=eq.false&name=ilike.*" + urlq(pat) + "*&limit=20", "", b, err) == 200)
        if (cJSON *a = cJSON_Parse(b.c_str())) { const cJSON *e = nullptr; cJSON_ArrayForEach(e, a) { Found f; f.group = true; f.id = jstr(e, "id"); f.name = jstr(e, "name"); f.sub = jstr(e, "description"); groups.push_back(f); } cJSON_Delete(a); }
    if (rest("GET", "profiles?select=id,username&username=ilike.*" + urlq(pat) + "*&limit=20", "", b, err) == 200)
        if (cJSON *a = cJSON_Parse(b.c_str())) { const cJSON *e = nullptr; cJSON_ArrayForEach(e, a) { Found f; f.id = jstr(e, "id"); f.name = jstr(e, "username"); users.push_back(f); } cJSON_Delete(a); }
    err.clear();
    return true;
}
inline bool group_leave(const std::string &gid, std::string &err)
{
    std::string uid, out;
    { std::lock_guard<std::mutex> lk(mx()); uid = cur().user_id; }
    const int st = rest("DELETE", "group_members?group_id=eq." + urlq(gid) + "&user_id=eq." + urlq(uid), "", out, err);
    return st >= 200 && st < 300;
}
// the photo: avatars/<uid>.jpg (public bucket, docs/social/supabase_update_avatar.sql), profiles.avatar_v = its version
inline std::string avatar_url(const std::string &uid, long long v) { return std::string(kUrl) + "/storage/v1/object/public/avatars/" + uid + ".jpg?v=" + std::to_string(v); }
inline bool avatar_put(const std::string &jpeg, long long &v, std::string &err)
{
    std::string uid;
    { std::lock_guard<std::mutex> lk(mx()); uid = cur().user_id; }
    if (!ensure(err)) return false;
    std::string hdr = auth_hdr();
    const std::size_t ct = hdr.find("Content-Type: application/json\r\n");
    if (ct != std::string::npos) hdr.erase(ct, 32);
    hdr += "Content-Type: image/jpeg\r\nx-upsert: true\r\n";
    std::string out;
    const int st = api_req("POST", std::string(kUrl) + "/storage/v1/object/avatars/" + uid + ".jpg", hdr, jpeg, out, 1 << 16);
    if (st < 200 || st >= 300) { err = "photo upload HTTP " + std::to_string(st) + (out.empty() ? "" : ": " + out.substr(0, 120)); return false; }
    v = static_cast<long long>(std::time(nullptr));
    // only avatar_v, only the caller (security definer). b47: true with err set = the photo is there but its version is
    // not (no set_avatar_v on the server): PS Play keeps the version itself, the others keep seeing the old one
    err.clear();
    const int rs = rpc("set_avatar_v", "{\"p_v\":" + std::to_string(v) + "}", out, err);
    if (rs / 100 == 2) err.clear();
    else err = "set_avatar_v: " + (err.empty() ? "HTTP " + std::to_string(rs) : err);
    return true;
}
// b47: the photo's bytes, read the same way as every other API call (api_req: PS Play's TLS, then libcurl) - before, the
// avatars came through the cover cache's downloader only, and nobody saw any photo. The public URL first, then the
// authenticated endpoint (a bucket that is not public, or its read rule missing). jpeg = the file (FF D8 ...).
inline bool avatar_get(const std::string &uid, std::string &jpeg, std::string &err)
{
    auto is_jpeg = [](const std::string &b) { return b.size() > 100 && static_cast<unsigned char>(b[0]) == 0xFF && static_cast<unsigned char>(b[1]) == 0xD8; };
    std::string body;
    const int st = api_req("GET", std::string(kUrl) + "/storage/v1/object/public/avatars/" + uid + ".jpg", base_hdr(), "", body, 1 << 20);
    if (st == 200 && is_jpeg(body)) { jpeg.swap(body); return true; }
    std::string b2;
    int st2 = -1;
    if (ensure(err))
    {
        st2 = api_req("GET", std::string(kUrl) + "/storage/v1/object/authenticated/avatars/" + uid + ".jpg", auth_hdr(), "", b2, 1 << 20);
        if (st2 == 200 && is_jpeg(b2)) { jpeg.swap(b2); return true; }
    }
    auto clip = [](const std::string &x) { std::string o; for (char c : x.substr(0, 90)) o += (c >= 0x20 && c < 0x7f) ? c : ' '; return o; };
    err = "public HTTP " + std::to_string(st) + (body.empty() ? "" : " " + clip(body)) + " | authenticated HTTP " + std::to_string(st2) + (b2.empty() ? "" : " " + clip(b2));
    return false;
}
inline long long avatar_v_of(const std::string &uid)
{
    std::string b, err;
    if (rest("GET", "profiles?select=avatar_v&id=eq." + urlq(uid), "", b, err) != 200) return 0;
    cJSON *a = cJSON_Parse(b.c_str());
    long long v = 0;
    if (cJSON_IsArray(a) && cJSON_GetArraySize(a) > 0) { const cJSON *x = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(a, 0), "avatar_v"); if (cJSON_IsNumber(x)) v = static_cast<long long>(x->valuedouble); }
    cJSON_Delete(a);
    return v;
}
inline std::string user_id() { std::lock_guard<std::mutex> lk(mx()); return cur().user_id; }

// ---- b46: the style B pages (docs/social/supabase_update_social_b.sql). Every call fails softly (false) on a server
// without that update: the pages then hide members, online, friends and the bio.
struct Stat { int members = 0, online = 0; };
inline bool group_stats(const std::vector<std::string> &gids, std::map<std::string, Stat> &out, std::string &err)
{
    std::string j = "{\"p_groups\":[";
    bool first = true;
    for (const auto &g : gids) { if (g.empty()) continue; j += first ? "\"" : ",\""; j += jesc(g) + "\""; first = false; }
    j += "]}";
    std::string body;
    if (rpc("group_stats", j, body, err) != 200) return false;
    cJSON *a = cJSON_Parse(body.c_str());
    if (!cJSON_IsArray(a)) { cJSON_Delete(a); return false; }
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a)
    {
        Stat st;
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(e, "members"), *o = cJSON_GetObjectItemCaseSensitive(e, "online");
        st.members = cJSON_IsNumber(m) ? m->valueint : 0;
        st.online = cJSON_IsNumber(o) ? o->valueint : 0;
        out[jstr(e, "gid")] = st;   // "" = the global room
    }
    cJSON_Delete(a);
    return true;
}
struct Person { std::string id, name, bio, state, role, game, game_at; long long avatar_v = 0; bool online = false; };   // b100: game = what a friend is playing (friends_last_played)
inline bool people_rpc(const std::string &fn, const std::string &json, std::vector<Person> &out, std::string &err)
{
    std::string body;
    if (rpc(fn, json, body, err) != 200) return false;
    cJSON *a = cJSON_Parse(body.c_str());
    if (!cJSON_IsArray(a)) { cJSON_Delete(a); return false; }
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a)
    {
        Person p;
        p.id = jstr(e, "user_id"); p.name = jstr(e, "username"); p.bio = jstr(e, "bio"); p.state = jstr(e, "state"); p.role = jstr(e, "role");
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(e, "avatar_v");
        p.avatar_v = cJSON_IsNumber(v) ? static_cast<long long>(v->valuedouble) : 0;
        p.online = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "online"));
        out.push_back(p);
    }
    cJSON_Delete(a);
    return true;
}
inline bool group_people(const std::string &gid, std::vector<Person> &out, std::string &err) { return people_rpc("group_people", "{\"p_group\":\"" + jesc(gid) + "\"}", out, err); }
inline cJSON *rpc_rows(const std::string &fn, const std::string &json, std::string &err);   // below (Social C)
inline bool my_friends(std::vector<Person> &out, std::string &err)
{
    if (!people_rpc("my_friends", "{}", out, err)) return false;
    std::string e2;   // b100: the friends who show what they are playing (optional, theirs): the title and the start time
    if (cJSON *a = rpc_rows("friends_last_played", "{}", e2))
    {
        const cJSON *x = nullptr;
        cJSON_ArrayForEach(x, a)
        {
            const std::string uid = jstr(x, "user_id");
            for (Person &p : out) if (p.id == uid) { p.game = jstr(x, "title"); p.game_at = jstr(x, "started_at"); }
        }
        cJSON_Delete(a);
    }
    return true;
}
inline bool friend_request(const std::string &uid, std::string &result, std::string &err)
{
    std::string b;
    if (rpc("friend_request", "{\"p_user\":\"" + jesc(uid) + "\"}", b, err) != 200) return false;
    result = b.find("friends") != std::string::npos ? "friends" : "sent";
    return true;
}
inline bool friend_answer(const std::string &uid, bool yes, std::string &err)
{
    std::string b;
    return rpc("friend_answer", "{\"p_user\":\"" + jesc(uid) + "\",\"p_accept\":" + (yes ? "true" : "false") + "}", b, err) / 100 == 2;
}
inline bool friend_remove(const std::string &uid, std::string &err) { std::string b; return rpc("friend_remove", "{\"p_user\":\"" + jesc(uid) + "\"}", b, err) / 100 == 2; }
inline bool set_bio(const std::string &bio, std::string &err) { std::string b; return rpc("set_bio", "{\"p_bio\":\"" + jesc(bio) + "\"}", b, err) / 100 == 2; }
inline void touch_presence() { std::string b, e; rpc("touch_presence", "{}", b, e); }
inline bool my_bio(std::string &bio)
{
    std::string b, err;
    if (rest("GET", "profiles?select=bio&id=eq." + urlq(user_id()), "", b, err) != 200) return false;
    cJSON *a = cJSON_Parse(b.c_str());
    const bool ok = cJSON_IsArray(a) && cJSON_GetArraySize(a) > 0;
    if (ok) bio = jstr(cJSON_GetArrayItem(a, 0), "bio");
    cJSON_Delete(a);
    return ok;
}
// ---------------------------------------------------------------- b50: status, notifications, board, unread, admin
struct Status { bool ok = false, profile = false, age_ok = false, rules_ok = false, banned = false, can_social = false; };
inline bool social_status(Status &st, std::string &err)
{
    std::string b;
    if (rpc("social_status", "{}", b, err) != 200) return false;
    cJSON *a = cJSON_Parse(b.c_str());
    const cJSON *e = cJSON_IsArray(a) ? cJSON_GetArrayItem(a, 0) : nullptr;
    if (e)
    {
        st.ok = true;
        st.profile = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "has_profile"));
        st.age_ok = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "age_ok"));
        st.rules_ok = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "rules_ok"));
        st.banned = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "banned"));
        st.can_social = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "can_social"));
    }
    cJSON_Delete(a);
    return st.ok;
}
inline bool accept_rules(bool age_ok, std::string &err) { std::string b; return rpc("accept_rules", std::string("{\"p_age_ok\":") + (age_ok ? "true" : "false") + "}", b, err) / 100 == 2; }
struct Notif { long long id = 0, post_id = 0, actor_avatar_v = 0; std::string kind, actor, actor_name, group_id, group_name, body, when; bool read = false; };
inline long long jnum(const cJSON *o, const char *k) { const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k); return cJSON_IsNumber(v) ? static_cast<long long>(v->valuedouble) : 0; }
inline bool notifications(std::vector<Notif> &out, std::string &err)
{
    std::string b;
    if (rpc("my_notifications", "{\"p_limit\":40}", b, err) != 200) return false;
    cJSON *a = cJSON_Parse(b.c_str());
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a)
    {
        Notif n;
        n.id = jnum(e, "id"); n.post_id = jnum(e, "post_id"); n.actor_avatar_v = jnum(e, "actor_avatar_v");
        n.kind = jstr(e, "kind"); n.actor = jstr(e, "actor"); n.actor_name = jstr(e, "actor_name"); n.group_id = jstr(e, "group_id");
        n.group_name = jstr(e, "group_name"); n.body = jstr(e, "body"); n.when = jstr(e, "created_at");
        n.read = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "read"));
        out.push_back(std::move(n));
    }
    cJSON_Delete(a);
    return true;
}
inline void notifications_read() { std::string b, e; rpc("notifications_read", "{}", b, e); }
inline bool unread(std::map<std::string, int> &out, std::string &err)
{
    std::string b;
    if (rpc("my_unread", "{}", b, err) != 200) return false;
    cJSON *a = cJSON_Parse(b.c_str());
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a) out[jstr(e, "room")] = static_cast<int>(jnum(e, "unread"));
    cJSON_Delete(a);
    return true;
}
inline void mark_read(const std::string &gid, long long last)
{
    std::string b, e;
    rpc("mark_read", std::string("{\"p_group\":") + (gid.empty() ? std::string("null") : "\"" + jesc(gid) + "\"") + ",\"p_last\":" + std::to_string(last) + "}", b, e);
}
struct Post { long long id = 0, avatar_v = 0; int likes = 0, comments = 0; bool liked = false, mine = false; std::string uid, name, body, when; };
inline bool feed(long long before, bool only_friends, std::vector<Post> &out, std::string &err)
{
    std::string b;
    const std::string j = std::string("{\"p_before\":") + (before > 0 ? std::to_string(before) : std::string("null")) + ",\"p_limit\":30,\"p_only_friends\":" + (only_friends ? "true" : "false") + "}";
    if (rpc("feed", j, b, err) != 200) return false;
    cJSON *a = cJSON_Parse(b.c_str());
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a)
    {
        Post p;
        p.id = jnum(e, "id"); p.avatar_v = jnum(e, "avatar_v"); p.likes = static_cast<int>(jnum(e, "likes")); p.comments = static_cast<int>(jnum(e, "comments"));
        p.liked = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "liked")); p.mine = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "mine"));
        p.uid = jstr(e, "user_id"); p.name = jstr(e, "username"); p.body = jstr(e, "body"); p.when = jstr(e, "created_at");
        out.push_back(std::move(p));
    }
    cJSON_Delete(a);
    return true;
}
inline bool post_create(const std::string &body, bool is_public, std::string &err) { std::string b; return rpc("post_create", "{\"p_body\":\"" + jesc(body) + "\",\"p_public\":" + (is_public ? "true" : "false") + "}", b, err) == 200; }
inline bool post_delete(long long id, std::string &err) { std::string b; return rpc("post_delete", "{\"p_post\":" + std::to_string(id) + "}", b, err) / 100 == 2; }
inline bool post_like(long long id, bool &now_liked, std::string &err) { std::string b; const int st = rpc("post_like", "{\"p_post\":" + std::to_string(id) + "}", b, err); now_liked = b.find("true") != std::string::npos; return st == 200; }
inline bool comment_create(long long post, const std::string &body, std::string &err) { std::string b; return rpc("comment_create", "{\"p_post\":" + std::to_string(post) + ",\"p_body\":\"" + jesc(body) + "\"}", b, err) == 200; }
struct Comment { std::string name, body, when; };
inline bool post_comments(long long post, std::vector<Comment> &out, std::string &err)
{
    std::string b;
    if (rpc("post_comments_of", "{\"p_post\":" + std::to_string(post) + "}", b, err) != 200) return false;
    cJSON *a = cJSON_Parse(b.c_str());
    const cJSON *e = nullptr;
    cJSON_ArrayForEach(e, a) { Comment c; c.name = jstr(e, "username"); c.body = jstr(e, "body"); c.when = jstr(e, "created_at"); out.push_back(std::move(c)); }
    cJSON_Delete(a);
    return true;
}
inline bool friend_request_name(const std::string &name, std::string &result, std::string &err)
{
    std::string b;
    if (rpc("friend_request_name", "{\"p_name\":\"" + jesc(name) + "\"}", b, err) != 200) return false;
    result = json_uuid(b);
    return true;
}
inline bool group_set_info(const std::string &gid, const std::string &name, const std::string &desc, std::string &err) { std::string b; return rpc("group_set_info", "{\"p_group\":\"" + jesc(gid) + "\",\"p_name\":\"" + jesc(name) + "\",\"p_desc\":\"" + jesc(desc) + "\"}", b, err) / 100 == 2; }
inline bool group_new_code(const std::string &gid, std::string &code, std::string &err) { std::string b; if (rpc("group_new_code", "{\"p_group\":\"" + jesc(gid) + "\"}", b, err) != 200) return false; code = json_uuid(b); return true; }
inline bool group_set_role(const std::string &gid, const std::string &uid, const char *role, std::string &err) { std::string b; return rpc("group_set_role", "{\"p_group\":\"" + jesc(gid) + "\",\"p_user\":\"" + jesc(uid) + "\",\"p_role\":\"" + role + "\"}", b, err) / 100 == 2; }
inline void housekeep() { std::string b, e; rpc("social_housekeep", "{}", b, e); }
inline std::string ago(const std::string &iso)   // "2026-11-05T17:20:56..." -> "5 min", "3 h", "2 d"
{
    int Y = 0, M = 0, D = 0, h = 0, mi = 0, se = 0;   // b50: no strptime / timegm on the console: by hand (UTC)
    if (iso.size() < 19 || std::sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &mi, &se) != 6) return std::string();
    const int y = Y - (M <= 2), era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    const int doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const long long days = static_cast<long long>(era) * 146097 + doe - 719468;
    const long long d = static_cast<long long>(std::time(nullptr)) - (days * 86400 + h * 3600 + mi * 60 + se);
    if (d < 60) return "now";
    if (d < 3600) return std::to_string(d / 60) + " min";
    if (d < 86400) return std::to_string(d / 3600) + " h";
    return std::to_string(d / 86400) + " d";
}

// ================================================================ b96: Social "C" (docs/social/supabase_social_c.sql)
// Rooms with roles, files with quotas and a cooldown (enforced by the server: errors come back as short codes such as
// "cooldown:102", turned into sentences by the page), replies, reactions, presence with what PS Play is doing.
inline long long iso_secs(const std::string &iso)   // "2026-11-05T17:20:56..." -> seconds since 1970 (UTC), 0 if unreadable
{
    int Y = 0, M = 0, D = 0, h = 0, mi = 0, se = 0;
    if (iso.size() < 19 || std::sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &mi, &se) != 6) return 0;
    const int y = Y - (M <= 2), era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    const int doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (static_cast<long long>(era) * 146097 + doe - 719468) * 86400 + h * 3600 + mi * 60 + se;
}
inline bool jbool(const cJSON *o, const char *k) { const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k); return cJSON_IsTrue(v); }
inline std::string q(const std::string &s) { return "\"" + jesc(s) + "\""; }          // a JSON string
inline std::string qn(const std::string &s) { return s.empty() ? std::string("null") : q(s); }   // "" -> null
inline cJSON *rpc_rows(const std::string &fn, const std::string &json, std::string &err)   // the rows of a set-returning RPC
{
    std::string b;
    if (rpc(fn, json, b, err) != 200) return nullptr;
    cJSON *a = cJSON_Parse(b.c_str());
    if (!cJSON_IsArray(a)) { if (a) cJSON_Delete(a); err = "bad answer"; return nullptr; }
    return a;
}
inline bool rpc_ok(const std::string &fn, const std::string &json, std::string &err) { std::string b; return rpc(fn, json, b, err) / 100 == 2; }

inline std::string sha256_hex(const std::string &data)
{
    unsigned char dg[32];
    mbedtls_sha256_context c;
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts_ret(&c, 0);
    mbedtls_sha256_update_ret(&c, reinterpret_cast<const unsigned char *>(data.data()), data.size());
    mbedtls_sha256_finish_ret(&c, dg);
    mbedtls_sha256_free(&c);
    char hex[65];
    for (int i = 0; i < 32; ++i) std::snprintf(hex + i * 2, 3, "%02x", dg[i]);
    return std::string(hex, 64);
}

// ---- the share container: "PPS1", the raw size (8 bytes LE), then zlib of { u16 name length, name, u32 size, data }...
// one file or a whole folder (a save slot); names are relative, never ".." or absolute
inline bool pack_files(const std::vector<std::pair<std::string, std::string>> &files, std::string &out)
{
    std::string raw;
    for (const auto &f : files)
    {
        const std::size_t n = std::min<std::size_t>(f.first.size(), 1000);
        raw.push_back(static_cast<char>(n & 0xff)); raw.push_back(static_cast<char>(n >> 8));
        raw.append(f.first, 0, n);
        const std::uint32_t z = static_cast<std::uint32_t>(f.second.size());
        for (int i = 0; i < 4; ++i) raw.push_back(static_cast<char>((z >> (8 * i)) & 0xff));
        raw += f.second;
    }
    uLongf cl = compressBound(static_cast<uLong>(raw.size()));
    std::string comp(cl, '\0');
    if (compress2(reinterpret_cast<Bytef *>(&comp[0]), &cl, reinterpret_cast<const Bytef *>(raw.data()), static_cast<uLong>(raw.size()), 9) != Z_OK) return false;
    comp.resize(cl);
    out = "PPS1";
    const std::uint64_t rs = raw.size();
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<char>((rs >> (8 * i)) & 0xff));
    out += comp;
    return true;
}
inline bool safe_rel(const std::string &n)
{
    if (n.empty() || n[0] == '/' || n.find("..") != std::string::npos || n.find('\\') != std::string::npos) return false;
    for (unsigned char c : n) if (c < 0x20) return false;
    return true;
}
inline bool unpack_files(const std::string &blob, std::vector<std::pair<std::string, std::string>> &files, std::string &err)
{
    files.clear();
    if (blob.size() < 12 || blob.compare(0, 4, "PPS1") != 0) { err = "not a PS Play share"; return false; }
    std::uint64_t rs = 0;
    for (int i = 0; i < 8; ++i) rs |= static_cast<std::uint64_t>(static_cast<unsigned char>(blob[4 + i])) << (8 * i);
    if (rs > (64u << 20)) { err = "share too big"; return false; }
    std::string raw(static_cast<std::size_t>(rs), '\0');
    uLongf rl = static_cast<uLongf>(rs);
    if (rs && uncompress(reinterpret_cast<Bytef *>(&raw[0]), &rl, reinterpret_cast<const Bytef *>(blob.data() + 12), static_cast<uLong>(blob.size() - 12)) != Z_OK) { err = "damaged share"; return false; }
    std::size_t p = 0;
    while (p + 2 <= raw.size())
    {
        const std::size_t n = static_cast<unsigned char>(raw[p]) | (static_cast<std::size_t>(static_cast<unsigned char>(raw[p + 1])) << 8);
        p += 2;
        if (p + n + 4 > raw.size()) { err = "damaged share"; return false; }
        std::string name = raw.substr(p, n);
        p += n;
        std::uint32_t z = 0;
        for (int i = 0; i < 4; ++i) z |= static_cast<std::uint32_t>(static_cast<unsigned char>(raw[p + i])) << (8 * i);
        p += 4;
        if (p + z > raw.size()) { err = "damaged share"; return false; }
        if (!safe_rel(name)) { err = "bad file name in the share"; return false; }
        files.emplace_back(name, raw.substr(p, z));
        p += z;
    }
    return !files.empty() || (err = "empty share", false);
}
inline bool read_whole(const std::string &path, std::string &data, std::size_t max_bytes)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    data.clear();
    char buf[65536];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) { data.append(buf, n); if (data.size() > max_bytes) { std::fclose(f); return false; } }
    std::fclose(f);
    return true;
}
// a folder, its files with relative names (at most 200 files, 32 MB before compression)
inline bool collect_dir(const std::string &dir, const std::string &rel, std::vector<std::pair<std::string, std::string>> &out, std::size_t &total, std::string &err)
{
    DIR *d = ::opendir(dir.c_str());
    if (!d) { err = "cannot open " + dir; return false; }
    bool ok = true;
    while (struct dirent *e = ::readdir(d))
    {
        const std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        const std::string full = dir + "/" + n, r = rel.empty() ? n : rel + "/" + n;
        struct stat st {};
        if (::stat(full.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { if (!collect_dir(full, r, out, total, err)) { ok = false; break; } continue; }
        std::string data;
        if (out.size() >= 200 || total + static_cast<std::size_t>(st.st_size) > (32u << 20) || !read_whole(full, data, 32u << 20)) { err = "the folder is too big"; ok = false; break; }
        total += data.size();
        out.emplace_back(r, std::move(data));
    }
    ::closedir(d);
    return ok;
}

// ---- presence, preferences, cards
inline void touch_presence(const std::string &activity) { std::string b, e; rpc("touch_presence", "{\"p_activity\":" + q(activity) + "}", b, e); }
struct LobbyFriend { std::string id, name, activity, status; long long avatar_v = 0; bool online = false; };
inline bool lobby_friends(std::vector<LobbyFriend> &out, std::string &err)
{
    cJSON *a = rpc_rows("lobby_friends", "{}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a) out.push_back({jstr(x, "user_id"), jstr(x, "username"), jstr(x, "activity"), jstr(x, "status_text"), jnum(x, "avatar_v"), jbool(x, "online")});
    cJSON_Delete(a);
    return true;
}
struct Prefs { std::string status, friend_req = "all", bio, created, role; bool show_activity = true; long long avatar_v = 0; };
inline bool my_prefs(Prefs &p, std::string &err)
{
    cJSON *a = rpc_rows("my_prefs", "{}", err);
    if (!a) return false;
    const cJSON *x = cJSON_GetArrayItem(a, 0);
    if (x)
    {
        p.status = jstr(x, "status_text"); p.friend_req = jstr(x, "friend_req_from"); p.bio = jstr(x, "bio");
        p.created = jstr(x, "created_at"); p.role = jstr(x, "role"); p.avatar_v = jnum(x, "avatar_v");
        p.show_activity = !cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(x, "show_activity"));
        if (p.friend_req.empty()) p.friend_req = "all";
    }
    cJSON_Delete(a);
    return x != nullptr || (err = "no profile", false);
}
// only what is given changes: status ("" clears it), activity on/off, who may ask for friendship (all / rooms / nobody)
inline bool set_prefs(const std::string *status, const bool *show, const std::string *freq, std::string &err)
{
    std::string j = "{";
    j += "\"p_status\":" + (status ? q(*status) : std::string("null"));
    j += ",\"p_show_activity\":" + (show ? std::string(*show ? "true" : "false") : std::string("null"));
    j += ",\"p_friend_req\":" + (freq ? q(*freq) : std::string("null")) + "}";
    return rpc_ok("set_social_prefs", j, err);
}
struct Card { std::string id, name, bio, status, activity, joined; long long avatar_v = 0; int friends = 0, rooms = 0, founded = 0, messages = 0, shares = 0; bool online = false, is_friend = false; };
inline bool profile_card(const std::string &uid, Card &c, std::string &err)
{
    cJSON *a = rpc_rows("profile_card", "{\"p_user\":" + qn(uid) + "}", err);
    if (!a) return false;
    const cJSON *x = cJSON_GetArrayItem(a, 0);
    if (x)
    {
        c.id = jstr(x, "user_id"); c.name = jstr(x, "username"); c.bio = jstr(x, "bio"); c.status = jstr(x, "status_text");
        c.activity = jstr(x, "activity"); c.joined = jstr(x, "joined"); c.avatar_v = jnum(x, "avatar_v");
        c.friends = static_cast<int>(jnum(x, "friends")); c.rooms = static_cast<int>(jnum(x, "rooms")); c.founded = static_cast<int>(jnum(x, "founded"));
        c.messages = static_cast<int>(jnum(x, "messages")); c.shares = static_cast<int>(jnum(x, "shares"));
        c.online = jbool(x, "online"); c.is_friend = jbool(x, "is_friend");
    }
    cJSON_Delete(a);
    return x != nullptr || (err = "not found", false);
}
struct Sugg { std::string id, name; long long avatar_v = 0; bool online = false; int shared = 0; };
inline bool friend_suggestions(std::vector<Sugg> &out, std::string &err)
{
    cJSON *a = rpc_rows("friend_suggestions", "{}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a) out.push_back({jstr(x, "user_id"), jstr(x, "username"), jnum(x, "avatar_v"), jbool(x, "online"), static_cast<int>(jnum(x, "shared"))});
    cJSON_Delete(a);
    return true;
}
struct Blocked { std::string id, name, when; };
inline bool my_blocks(std::vector<Blocked> &out, std::string &err)
{
    cJSON *a = rpc_rows("my_blocks", "{}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a) out.push_back({jstr(x, "user_id"), jstr(x, "username"), jstr(x, "created_at")});
    cJSON_Delete(a);
    return true;
}
inline bool unblock(const std::string &uid, std::string &err) { return rpc_ok("unblock", "{\"p_user\":" + q(uid) + "}", err); }

// ---- rooms
struct Room { std::string id, name, desc, category, role, faces, owner; bool priv = true, member = false; int members = 0, online = 0; };
inline void rooms_parse(cJSON *a, std::vector<Room> &out, bool mine)
{
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a)
    {
        Room r;
        r.id = jstr(x, "id"); r.name = jstr(x, "name"); r.desc = jstr(x, "description"); r.category = jstr(x, "category");
        r.role = jstr(x, "role"); r.faces = jstr(x, "faces"); r.owner = jstr(x, "owner");
        r.priv = mine ? jbool(x, "is_private") : false;
        r.member = mine || jbool(x, "is_member");
        r.members = static_cast<int>(jnum(x, "members")); r.online = static_cast<int>(jnum(x, "online"));
        out.push_back(r);
    }
}
inline bool my_rooms(std::vector<Room> &out, std::string &err)
{
    cJSON *a = rpc_rows("my_rooms", "{}", err);
    if (!a) return false;
    rooms_parse(a, out, true);
    cJSON_Delete(a);
    return true;
}
inline bool rooms_discover(const std::string &cat, const std::string &query, std::vector<Room> &out, std::string &err)
{
    cJSON *a = rpc_rows("rooms_discover", "{\"p_category\":" + qn(cat) + ",\"p_query\":" + qn(query) + "}", err);
    if (!a) return false;
    rooms_parse(a, out, false);
    cJSON_Delete(a);
    return true;
}
struct RoomInfo
{
    std::string id, name, desc, category, share_policy, pinned_user, pinned_body, code, my_role, muted_until, owner_name, created;
    bool priv = true;
    int slow = 0, members = 0, online = 0, files = 0, pins = 0;
    long long pinned_id = 0, files_bytes = 0;
};
inline bool room_info(const std::string &gid, RoomInfo &r, std::string &err)
{
    cJSON *a = rpc_rows("room_info", "{\"p_group\":" + q(gid) + "}", err);
    if (!a) return false;
    const cJSON *x = cJSON_GetArrayItem(a, 0);
    if (x)
    {
        r.id = jstr(x, "id"); r.name = jstr(x, "name"); r.desc = jstr(x, "description"); r.category = jstr(x, "category");
        r.share_policy = jstr(x, "share_policy"); r.pinned_user = jstr(x, "pinned_user"); r.pinned_body = jstr(x, "pinned_body");
        r.code = jstr(x, "invite_code"); r.my_role = jstr(x, "my_role"); r.muted_until = jstr(x, "my_muted_until");
        r.owner_name = jstr(x, "owner_name"); r.created = jstr(x, "created_at"); r.priv = jbool(x, "is_private");
        r.slow = static_cast<int>(jnum(x, "slow_seconds")); r.members = static_cast<int>(jnum(x, "members")); r.online = static_cast<int>(jnum(x, "online"));
        r.files = static_cast<int>(jnum(x, "files")); r.pins = static_cast<int>(jnum(x, "pins"));
        r.pinned_id = jnum(x, "pinned_message"); r.files_bytes = jnum(x, "files_bytes");
    }
    cJSON_Delete(a);
    return x != nullptr || (err = "not found", false);
}
struct Member { std::string id, name, role, activity, muted_until; long long avatar_v = 0; bool online = false; };
inline bool room_members(const std::string &gid, std::vector<Member> &out, std::string &err)
{
    cJSON *a = rpc_rows("room_members", "{\"p_group\":" + q(gid) + "}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a) out.push_back({jstr(x, "user_id"), jstr(x, "username"), jstr(x, "role"), jstr(x, "activity"), jstr(x, "muted_until"), jnum(x, "avatar_v"), jbool(x, "online")});
    cJSON_Delete(a);
    return true;
}
inline bool member_action(const std::string &gid, const std::string &uid, const std::string &action, int minutes, std::string &err)
{
    return rpc_ok("group_member_action", "{\"p_group\":" + q(gid) + ",\"p_user\":" + q(uid) + ",\"p_action\":" + q(action) + ",\"p_minutes\":" + std::to_string(minutes) + "}", err);
}
// a room's settings: pass only the fields to change, as JSON members ("\"p_slow\":10")
inline bool room_settings(const std::string &gid, const std::string &fields, std::string &err)
{
    return rpc_ok("group_settings", "{\"p_group\":" + q(gid) + (fields.empty() ? "" : "," + fields) + "}", err);
}
inline bool room_create(const std::string &name, bool priv, const std::string &desc, std::string &id, std::string &err)
{
    cJSON *a = rpc_rows("group_create", "{\"p_name\":" + q(name) + ",\"p_private\":" + (priv ? "true" : "false") + ",\"p_desc\":" + qn(desc) + "}", err);
    if (!a) return false;
    id = jstr(cJSON_GetArrayItem(a, 0), "id");
    cJSON_Delete(a);
    return !id.empty() || (err = "no room made", false);
}
inline bool room_join(const std::string &gid, std::string &err) { std::string b; return rpc("join_group", "{\"p_group\":" + q(gid) + "}", b, err) == 200; }
inline bool room_invite(const std::string &gid, const std::string &uid, std::string &err) { return rpc_ok("room_invite", "{\"p_group\":" + q(gid) + ",\"p_user\":" + q(uid) + "}", err); }

// ---- the chat of a room ("" = the global room)
struct RMsg
{
    long long id = 0, reply_to = 0, avatar_v = 0, share_size = 0;
    std::string uid, user, body, at, reply_user, reply_body, share_id, share_kind, share_title, reactions, mine;
};
inline bool room_messages(const std::string &gid, long long after, int limit, std::vector<RMsg> &out, std::string &err)
{
    cJSON *a = rpc_rows("room_messages", "{\"p_group\":" + qn(gid) + ",\"p_after\":" + std::to_string(after) + ",\"p_limit\":" + std::to_string(limit) + "}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a)
    {
        RMsg m;
        m.id = jnum(x, "id"); m.uid = jstr(x, "user_id"); m.user = jstr(x, "username"); m.avatar_v = jnum(x, "avatar_v");
        m.body = jstr(x, "body"); m.at = jstr(x, "created_at"); m.reply_to = jnum(x, "reply_to"); m.reply_user = jstr(x, "reply_user");
        m.reply_body = jstr(x, "reply_body"); m.share_id = jstr(x, "share_id"); m.share_kind = jstr(x, "share_kind");
        m.share_title = jstr(x, "share_title"); m.share_size = jnum(x, "share_size"); m.reactions = jstr(x, "reactions"); m.mine = jstr(x, "my_reactions");
        out.push_back(m);
    }
    cJSON_Delete(a);
    return true;
}
// ---- b100: the web site's features on the console (server: migrations social_* applied with the Supabase connector)
// per-chat preferences, shared with social.insidematrixdev.com (chat_prefs): room = a group id, or "global"
struct ChatPref { bool muted = false; long long cleared = 0; };
inline bool my_chat_prefs(std::map<std::string, ChatPref> &out, std::string &err)
{
    cJSON *a = rpc_rows("my_chat_prefs", "{}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a) { ChatPref p; p.muted = jbool(x, "muted"); p.cleared = jnum(x, "cleared_upto"); out[jstr(x, "room")] = p; }
    cJSON_Delete(a);
    return true;
}
// muted: -1 leaves it, 0 / 1; cleared: -1 leaves it, else "delete for me" up to that message
inline bool chat_pref_set(const std::string &room, int muted, long long cleared, std::string &err)
{
    return rpc_ok("chat_pref_set", "{\"p_room\":" + q(room) + ",\"p_muted\":" + (muted < 0 ? "null" : muted ? "true" : "false") +
                                   ",\"p_cleared\":" + (cleared < 0 ? std::string("null") : std::to_string(cleared)) + "}", err);
}
// read receipts: how far the other members read a room (room_seen; never the global chat)
struct Seen { std::string uid, name; long long last = 0; };
inline bool room_seen(const std::string &gid, std::vector<Seen> &out, std::string &err)
{
    cJSON *a = rpc_rows("room_seen", "{\"p_group\":" + qn(gid) + "}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a) { Seen s; s.uid = jstr(x, "user_id"); s.name = jstr(x, "username"); s.last = jnum(x, "last_id"); out.push_back(s); }
    cJSON_Delete(a);
    return true;
}
inline bool set_read_receipts(bool on, std::string &err) { return rpc_ok("set_read_receipts", std::string("{\"p\":") + (on ? "true" : "false") + "}", err); }
inline bool set_notifs_muted(bool on, std::string &err) { return rpc_ok("set_notifs_muted", std::string("{\"p\":") + (on ? "true" : "false") + "}", err); }
// friends' games ("what I am playing", started from PS Play): started_at is the server's ISO time (UTC)
struct LastPlayed { std::string title, tid, at; };
inline bool friends_last_played(std::map<std::string, LastPlayed> &out, std::string &err)
{
    cJSON *a = rpc_rows("friends_last_played", "{}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a) { LastPlayed l; l.title = jstr(x, "title"); l.tid = jstr(x, "tid"); l.at = jstr(x, "started_at"); out[jstr(x, "user_id")] = l; }
    cJSON_Delete(a);
    return true;
}
// moderation: every room (public, private, private chats); moderators only, it only reads
struct ModRoom { std::string id, name, owner, member_names, last_at; bool priv = false, dm = false; int members = 0; long long last_id = 0; };
inline bool mod_rooms(std::vector<ModRoom> &out, std::string &err)
{
    cJSON *a = rpc_rows("mod_rooms", "{}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a)
    {
        ModRoom r;
        r.id = jstr(x, "room_id"); r.name = jstr(x, "room_name"); r.owner = jstr(x, "owner_name"); r.member_names = jstr(x, "member_names");
        r.last_at = jstr(x, "last_at"); r.priv = jbool(x, "private"); r.dm = jbool(x, "dm");
        r.members = static_cast<int>(jnum(x, "members")); r.last_id = jnum(x, "last_id");
        out.push_back(r);
    }
    cJSON_Delete(a);
    return true;
}
inline bool message_send(const std::string &gid, const std::string &body, long long reply, const std::string &share, std::string &err)
{
    return rpc_ok("message_send", "{\"p_group\":" + qn(gid) + ",\"p_body\":" + q(body) + ",\"p_reply\":" + (reply > 0 ? std::to_string(reply) : std::string("null")) + ",\"p_share\":" + qn(share) + "}", err);
}
// b100: "what I am playing" (docs/social: migration social_last_played) - optional, off by default, friends only.
// PS Play closes while a game runs: the title and the start time are stored when PS Play starts it.
inline bool set_last_played(const std::string &title, const std::string &tid, std::string &err)
{ return rpc_ok("set_last_played", "{\"p_title\":" + q(title) + ",\"p_tid\":" + q(tid) + "}", err); }
// b100: "your PS5" on social.insidematrixdev.com - this console's address for its web panel (migration social_user_consoles)
inline bool console_register(const std::string &name, const std::string &ip, int port, std::string &err)
{ return rpc_ok("console_register", "{\"p_name\":" + q(name) + ",\"p_ip\":" + q(ip) + ",\"p_port\":" + std::to_string(port) + "}", err); }
inline bool set_show_last_played(bool on, std::string &err)
{ return rpc_ok("set_show_last_played", std::string("{\"p\":") + (on ? "true" : "false") + "}", err); }
inline bool message_delete(long long id, std::string &err) { return rpc_ok("message_delete", "{\"p_message\":" + std::to_string(id) + "}", err); }
inline bool react(long long id, const std::string &kind, bool &on, std::string &err)
{
    std::string b;
    const int st = rpc("react", "{\"p_message\":" + std::to_string(id) + ",\"p_kind\":" + q(kind) + "}", b, err);
    on = b.find("true") != std::string::npos;
    return st == 200;
}
inline bool pin_message(const std::string &gid, long long id, std::string &err)
{
    return rpc_ok("pin_message", "{\"p_group\":" + q(gid) + ",\"p_message\":" + (id > 0 ? std::to_string(id) : std::string("null")) + "}", err);
}

// ---- files
struct Allowance
{
    int wait_s = 0, day_files = 0, day_files_max = 10, pins = 0, pins_max = 5, ttl_days = 30;
    long long day_bytes = 0, day_bytes_max = 0, user_bytes = 0, user_bytes_max = 0, room_bytes = 0, room_bytes_max = 0, global_bytes = 0, global_max = 0, max_file = 4 << 20;
    bool can = false;
    std::string reason;
};
inline bool share_allowance(const std::string &gid, Allowance &al, std::string &err)
{
    cJSON *a = rpc_rows("share_allowance", "{\"p_group\":" + qn(gid) + "}", err);
    if (!a) return false;
    const cJSON *x = cJSON_GetArrayItem(a, 0);
    if (x)
    {
        al.wait_s = static_cast<int>(jnum(x, "wait_s")); al.day_files = static_cast<int>(jnum(x, "day_files")); al.day_files_max = static_cast<int>(jnum(x, "day_files_max"));
        al.day_bytes = jnum(x, "day_bytes"); al.day_bytes_max = jnum(x, "day_bytes_max"); al.user_bytes = jnum(x, "user_bytes"); al.user_bytes_max = jnum(x, "user_bytes_max");
        al.room_bytes = jnum(x, "room_bytes"); al.room_bytes_max = jnum(x, "room_bytes_max"); al.pins = static_cast<int>(jnum(x, "pins")); al.pins_max = static_cast<int>(jnum(x, "pins_max"));
        al.global_bytes = jnum(x, "global_bytes"); al.global_max = jnum(x, "global_max"); al.max_file = jnum(x, "max_file"); al.ttl_days = static_cast<int>(jnum(x, "ttl_days"));
        al.can = jbool(x, "can_share"); al.reason = jstr(x, "reason");
    }
    cJSON_Delete(a);
    return x != nullptr || (err = "no answer", false);
}
struct RFile { std::string id, kind, title, desc, title_id, created, expires, owner, owner_name, file_name; long long size = 0; int downloads = 0; bool pinned = false, mine = false; };
inline bool room_files(const std::string &gid, const std::string &kind, std::vector<RFile> &out, std::string &err)
{
    cJSON *a = rpc_rows("room_files", "{\"p_group\":" + qn(gid) + ",\"p_kind\":" + qn(kind) + "}", err);
    if (!a) return false;
    out.clear();
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a)
    {
        RFile f;
        f.id = jstr(x, "id"); f.kind = jstr(x, "kind"); f.title = jstr(x, "title"); f.desc = jstr(x, "description"); f.title_id = jstr(x, "title_id");
        f.created = jstr(x, "created_at"); f.expires = jstr(x, "expires_at"); f.owner = jstr(x, "owner"); f.owner_name = jstr(x, "owner_name");
        f.file_name = jstr(x, "file_name"); f.size = jnum(x, "size"); f.downloads = static_cast<int>(jnum(x, "downloads"));
        f.pinned = jbool(x, "pinned"); f.mine = jbool(x, "mine");
        out.push_back(f);
    }
    cJSON_Delete(a);
    return true;
}
// one share: the same bytes already in the room are reused (existing = true, nothing uploaded); else upload + confirm
inline bool share_put(const std::string &gid, const std::string &kind, const std::string &title, const std::string &desc, const std::string &title_id,
                      const std::string &file_name, const std::string &blob, std::string &share_id, bool &existing, std::string &err)
{
    existing = false;
    const std::string j = "{\"p_kind\":" + q(kind) + ",\"p_title\":" + q(title) + ",\"p_desc\":" + qn(desc) + ",\"p_title_id\":" + qn(title_id)
                        + ",\"p_group\":" + qn(gid) + ",\"p_size\":" + std::to_string(blob.size()) + ",\"p_sha256\":" + q(sha256_hex(blob))
                        + ",\"p_file_name\":" + q(file_name) + "}";
    cJSON *a = rpc_rows("share_create", j, err);
    if (!a) return false;
    const cJSON *x = cJSON_GetArrayItem(a, 0);
    share_id = jstr(x, "id");
    existing = jbool(x, "existing");
    cJSON_Delete(a);
    if (share_id.empty()) { err = "no share made"; return false; }
    if (existing) return true;
    if (!ensure(err)) return false;
    std::string hdr = auth_hdr(), out;
    const std::size_t ct = hdr.find("Content-Type: application/json\r\n");
    if (ct != std::string::npos) hdr.erase(ct, 32);
    hdr += "Content-Type: application/octet-stream\r\nx-upsert: false\r\n";   // written once: no update policy on purpose
    const int st = api_req("POST", std::string(kUrl) + "/storage/v1/object/shared/" + share_id + "/file", hdr, blob, out, 1 << 20);
    if (st < 200 || st >= 300) { err = "upload HTTP " + std::to_string(st); PPL_W("social", "share upload: %d %.120s", st, out.c_str()); return false; }
    std::string b;
    if (rpc("share_confirm", "{\"p_share\":" + q(share_id) + "}", b, err) != 200) return false;
    if (b.find("true") == std::string::npos) { err = "the server did not accept the file"; return false; }
    return true;
}
inline bool share_get(const std::string &id, std::string &blob, RFile &meta, std::string &err)
{
    cJSON *a = rpc_rows("share_download", "{\"p_share\":" + q(id) + "}", err);
    if (!a) return false;
    const cJSON *x = cJSON_GetArrayItem(a, 0);
    const std::string path = jstr(x, "path");
    meta.id = id; meta.kind = jstr(x, "kind"); meta.title = jstr(x, "title"); meta.title_id = jstr(x, "title_id"); meta.file_name = jstr(x, "file_name"); meta.size = jnum(x, "size");
    cJSON_Delete(a);
    if (path.empty()) { err = "not found"; return false; }
    return download("shared", path, blob, err);
}
inline bool share_pin(const std::string &id, bool on, std::string &err) { return rpc_ok("share_pin", "{\"p_share\":" + q(id) + ",\"p_on\":" + (on ? "true" : "false") + "}", err); }
inline bool share_delete(const std::string &id, std::string &err) { return rpc_ok("share_delete", "{\"p_share\":" + q(id) + "}", err); }

// ---- deleting files: only the Storage API frees the space (SQL deletes are refused since March 2026)
inline bool storage_delete(const std::string &bucket, const std::vector<std::string> &paths, std::string &err)
{
    if (paths.empty()) return true;
    if (!ensure(err)) return false;
    std::string j = "{\"prefixes\":[", out;
    for (std::size_t i = 0; i < paths.size(); ++i) j += (i ? "," : "") + q(paths[i]);
    j += "]}";
    const int st = api_req("DELETE", std::string(kUrl) + "/storage/v1/object/" + bucket, auth_hdr(), j, out, 1 << 20);
    if (st < 200 || st >= 300) { err = "delete HTTP " + std::to_string(st); return false; }
    return true;
}
inline std::vector<std::string> storage_list(const std::string &bucket, const std::string &folder)
{
    std::vector<std::string> names;
    std::string err, out;
    if (!ensure(err)) return names;
    const int st = api_req("POST", std::string(kUrl) + "/storage/v1/object/list/" + bucket, auth_hdr(), "{\"prefix\":" + q(folder) + ",\"limit\":100,\"offset\":0}", out, 1 << 20);
    if (st != 200) return names;
    if (cJSON *a = cJSON_Parse(out.c_str()))
    {
        const cJSON *x = nullptr;
        cJSON_ArrayForEach(x, a) { const std::string n = jstr(x, "name"); if (!n.empty()) names.push_back(folder + "/" + n); }
        cJSON_Delete(a);
    }
    return names;
}
// the trash this console may empty (its own files; all of them for a moderator): returns how many went
inline int trash_clean(std::string &err)
{
    cJSON *a = rpc_rows("my_trash", "{}", err);
    if (!a) return -1;
    std::vector<std::string> done;
    int n = 0;
    const cJSON *x = nullptr;
    cJSON_ArrayForEach(x, a)
    {
        const std::string bucket = jstr(x, "bucket"), path = jstr(x, "path");
        if (path.size() < 2) continue;
        const std::string folder = path.substr(0, path.size() - 1);
        std::vector<std::string> names = storage_list(bucket, folder);
        if (std::find(names.begin(), names.end(), folder + "/file") == names.end()) names.push_back(folder + "/file");
        std::string e2;
        if (storage_delete(bucket, names, e2)) { done.push_back(path); ++n; }
        else PPL_W("social", "trash %s: %s", path.c_str(), e2.c_str());
    }
    cJSON_Delete(a);
    if (!done.empty())
    {
        std::string j = "{\"p_paths\":[";
        for (std::size_t i = 0; i < done.size(); ++i) j += (i ? "," : "") + q(done[i]);
        rpc_ok("trash_done", j + "]}", err);
    }
    return n;
}
// account removal: the files first (through the Storage API), then the rows
inline bool delete_account_all(std::string &err)
{
    cJSON *a = rpc_rows("my_storage_objects", "{}", err);
    if (a)
    {
        std::map<std::string, std::vector<std::string>> by;
        const cJSON *x = nullptr;
        cJSON_ArrayForEach(x, a) by[jstr(x, "bucket")].push_back(jstr(x, "path"));
        cJSON_Delete(a);
        for (const auto &b : by) { std::string e2; if (!storage_delete(b.first, b.second, e2)) PPL_W("social", "account files %s: %s", b.first.c_str(), e2.c_str()); }
    }
    return delete_account(err);
}
} // namespace social
} // namespace psplay
