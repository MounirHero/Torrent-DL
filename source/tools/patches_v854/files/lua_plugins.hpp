// v8.54: catalog plugins in Lua 5.4 (PacBrew liblua).
// A plugin is /data/ps_play/plugins/<name>/main.lua. It may set   plugin = { name = "...", description = "..." }
// and must define   function list(path)   returning an array of items:
//   { title = "...", info = "...", url = "https://..." }   -> played by PS Play
//   { title = "...", info = "...", folder = "some-id" }   -> opened by calling list("some-id")
// list(nil) is the plugin's first page.
// Sandbox: only the base, string, table, math and utf8 libraries (no io, os, require, dofile,
// loadfile): a plugin cannot touch files or run commands. It gets psplay.http_get(url) -> body,
// status; psplay.json(text) -> table; psplay.urlencode(s); psplay.log(text).
// Every run uses a fresh Lua state in the caller's thread and is stopped after 20 s (instruction hook).
#pragma once
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}
#include "ppcore/cJSON.h"

namespace psplay
{
struct LuaItem
{
    std::string title, info, url, folder;
};
using LuaHttpGet = std::function<int(const std::string &url, std::string &body)>;
using LuaLog = std::function<void(const std::string &text)>;

namespace luapl_detail
{
struct Ctx
{
    LuaHttpGet http;
    LuaLog log;
    std::chrono::steady_clock::time_point start;
    double limit_s = 20.0;
};
inline Ctx *ctx_of(lua_State *L)
{
    lua_getfield(L, LUA_REGISTRYINDEX, "psplay.ctx");
    Ctx *c = static_cast<Ctx *>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return c;
}
inline void hook(lua_State *L, lua_Debug *)
{
    Ctx *c = ctx_of(L);
    if (c && std::chrono::duration<double>(std::chrono::steady_clock::now() - c->start).count() > c->limit_s)
        luaL_error(L, "plugin stopped: it ran for more than %d seconds", static_cast<int>(c->limit_s));
}
inline int l_http_get(lua_State *L)
{
    const char *url = luaL_checkstring(L, 1);
    Ctx *c = ctx_of(L);
    std::string body;
    const int st = c && c->http ? c->http(url, body) : -1;
    if (st < 200 || st >= 400) { lua_pushnil(L); lua_pushinteger(L, st); return 2; }
    lua_pushlstring(L, body.data(), body.size());
    lua_pushinteger(L, st);
    return 2;
}
inline void push_json(lua_State *L, const cJSON *j, int depth)
{
    if (depth > 64 || !j) { lua_pushnil(L); return; }
    if (cJSON_IsObject(j))
    {
        lua_newtable(L);
        for (const cJSON *e = j->child; e; e = e->next)
        {
            push_json(L, e, depth + 1);
            lua_setfield(L, -2, e->string ? e->string : "");
        }
    }
    else if (cJSON_IsArray(j))
    {
        lua_newtable(L);
        int i = 1;
        for (const cJSON *e = j->child; e; e = e->next) { push_json(L, e, depth + 1); lua_rawseti(L, -2, i++); }
    }
    else if (cJSON_IsString(j)) lua_pushstring(L, j->valuestring);
    else if (cJSON_IsNumber(j)) lua_pushnumber(L, j->valuedouble);
    else if (cJSON_IsBool(j)) lua_pushboolean(L, cJSON_IsTrue(j));
    else lua_pushnil(L);
}
inline int l_json(lua_State *L)
{
    size_t n = 0;
    const char *t = luaL_checklstring(L, 1, &n);
    cJSON *j = cJSON_ParseWithLength(t, n);
    if (!j) { lua_pushnil(L); return 1; }
    push_json(L, j, 0);
    cJSON_Delete(j);
    return 1;
}
inline int l_urlencode(lua_State *L)
{
    const char *s = luaL_checkstring(L, 1);
    std::string o;
    char b[4];
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p; ++p)
        if (std::isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') o += static_cast<char>(*p);
        else { std::snprintf(b, sizeof(b), "%%%02X", *p); o += b; }
    lua_pushlstring(L, o.data(), o.size());
    return 1;
}
inline int l_log(lua_State *L)
{
    Ctx *c = ctx_of(L);
    if (c && c->log) c->log(luaL_checkstring(L, 1));
    return 0;
}
inline std::string field(lua_State *L, int idx, const char *k)
{
    lua_getfield(L, idx, k);
    std::string v = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    return v;
}
// a fresh sandboxed state with the plugin loaded; nullptr + err on failure
inline lua_State *open_plugin(const std::string &main_lua, Ctx &ctx, std::string &err)
{
    lua_State *L = luaL_newstate();
    if (!L) { err = "no memory"; return nullptr; }
    static const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base}, {LUA_STRLIBNAME, luaopen_string}, {LUA_TABLIBNAME, luaopen_table},
                                    {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}};
    for (const auto &l : libs) { luaL_requiref(L, l.name, l.func, 1); lua_pop(L, 1); }
    for (const char *bad : {"dofile", "loadfile", "require", "collectgarbage"}) { lua_pushnil(L); lua_setglobal(L, bad); }
    lua_pushlightuserdata(L, &ctx);
    lua_setfield(L, LUA_REGISTRYINDEX, "psplay.ctx");
    static const luaL_Reg api[] = {{"http_get", l_http_get}, {"json", l_json}, {"urlencode", l_urlencode}, {"log", l_log}, {nullptr, nullptr}};
    luaL_newlib(L, api);
    lua_setglobal(L, "psplay");
    ctx.start = std::chrono::steady_clock::now();
    lua_sethook(L, hook, LUA_MASKCOUNT, 10000);
    if (luaL_loadfilex(L, main_lua.c_str(), "t") != LUA_OK || lua_pcall(L, 0, 0, 0) != LUA_OK)
    {
        err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "cannot load";
        lua_close(L);
        return nullptr;
    }
    return L;
}
} // namespace luapl_detail

// name and description of a plugin (from its "plugin" table); false if it does not load
inline bool lua_plugin_info(const std::string &main_lua, std::string &name, std::string &desc, std::string &err)
{
    luapl_detail::Ctx ctx;
    ctx.limit_s = 5.0;
    lua_State *L = luapl_detail::open_plugin(main_lua, ctx, err);
    if (!L) return false;
    lua_getglobal(L, "plugin");
    if (lua_istable(L, -1)) { name = luapl_detail::field(L, -1, "name"); desc = luapl_detail::field(L, -1, "description"); }
    lua_close(L);
    return true;
}
// run list(path) and collect the items
inline bool lua_plugin_list(const std::string &main_lua, const std::string &path, const LuaHttpGet &http, const LuaLog &log,
                            std::vector<LuaItem> &out, std::string &err)
{
    out.clear();
    luapl_detail::Ctx ctx;
    ctx.http = http;
    ctx.log = log;
    lua_State *L = luapl_detail::open_plugin(main_lua, ctx, err);
    if (!L) return false;
    lua_getglobal(L, "list");
    if (!lua_isfunction(L, -1)) { err = "the plugin has no list() function"; lua_close(L); return false; }
    if (path.empty()) lua_pushnil(L); else lua_pushlstring(L, path.data(), path.size());
    if (lua_pcall(L, 1, 1, 0) != LUA_OK)
    {
        err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
        lua_close(L);
        return false;
    }
    if (lua_istable(L, -1))
    {
        const lua_Integer n = luaL_len(L, -1);
        for (lua_Integer i = 1; i <= n && i <= 2000; ++i)
        {
            lua_rawgeti(L, -1, i);
            if (lua_istable(L, -1))
            {
                LuaItem it;
                it.title = luapl_detail::field(L, -1, "title");
                it.info = luapl_detail::field(L, -1, "info");
                it.url = luapl_detail::field(L, -1, "url");
                it.folder = luapl_detail::field(L, -1, "folder");
                if (!it.title.empty() && (!it.url.empty() || !it.folder.empty())) out.push_back(it);
            }
            lua_pop(L, 1);
        }
    }
    lua_close(L);
    return true;
}
} // namespace psplay
