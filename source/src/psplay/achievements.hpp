// v8.56: RetroAchievements (rcheevos) for the libretro cores: NES, Master System, Game Gear, PS1,
// Atari 7800. Memory is read through rc_libretro (the RetroArch helper that maps each core's RAM to
// RetroAchievements addresses). Server calls run in worker threads; their answers are handed back
// to rc_client on the main thread (ra_tick), because rc_client is not meant to be called from
// several threads. Softcore mode: save states and fast forward stay allowed.
#pragma once
#define RC_CLIENT_SUPPORTS_HASH 1
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include "psplay/rcheevos/rc_client.h"
#include "psplay/rcheevos/rc_consoles.h"
#include "psplay/rcheevos/rc_libretro.h"
#include "psplay/net.hpp"
#include "psplay/plog.hpp"

extern "C" {
void *nes_retro_get_memory_data(unsigned id);
size_t nes_retro_get_memory_size(unsigned id);
void *sms_retro_get_memory_data(unsigned id);
size_t sms_retro_get_memory_size(unsigned id);
void *a78_retro_get_memory_data(unsigned id);
size_t a78_retro_get_memory_size(unsigned id);
void *retro_get_memory_data(unsigned id); // PS1 (pcsx_rearmed)
size_t retro_get_memory_size(unsigned id);
}

namespace psplay
{
namespace ra
{
// emu_core.h EmuSystem values: GB 0, MD 1, PS1 2, NES 3, SMS 4, A7800 5, GG 7
inline uint32_t console_for(int sys)
{
    switch (sys)
    {
    case 3: return RC_CONSOLE_NINTENDO;
    case 4: return RC_CONSOLE_MASTER_SYSTEM;
    case 7: return RC_CONSOLE_GAME_GEAR;
    case 2: return RC_CONSOLE_PLAYSTATION;
    case 5: return RC_CONSOLE_ATARI_7800;
    default: return 0; // Game Boy and Mega Drive cores are not libretro: not supported yet
    }
}
struct State
{
    rc_client_t *client = nullptr;
    rc_libretro_memory_regions_t regions{};
    bool regions_ok = false, game_loaded = false;
    int sys = -1;
    std::mutex mx;
    std::deque<std::function<void()>> pending; // run on the main thread
    std::deque<std::string> notes;             // shown by the app
    std::string user, token, login_pass_user;
};
inline State &st()
{
    static State s;
    return s;
}
inline void note(const std::string &t)
{
    std::lock_guard<std::mutex> lk(st().mx);
    st().notes.push_back(t);
}
inline void core_mem_info(uint32_t id, rc_libretro_core_memory_info_t *info)
{
    void *d = nullptr;
    size_t n = 0;
    switch (st().sys)
    {
    case 3: d = nes_retro_get_memory_data(id); n = nes_retro_get_memory_size(id); break;
    case 4: case 7: d = sms_retro_get_memory_data(id); n = sms_retro_get_memory_size(id); break;
    case 5: d = a78_retro_get_memory_data(id); n = a78_retro_get_memory_size(id); break;
    case 2: d = retro_get_memory_data(id); n = retro_get_memory_size(id); break;
    default: break;
    }
    info->data = static_cast<uint8_t *>(d);
    info->size = d ? n : 0;
}
inline uint32_t RC_CCONV read_memory(uint32_t address, uint8_t *buffer, uint32_t num_bytes, rc_client_t *)
{
    if (!st().regions_ok) return 0;
    return rc_libretro_memory_read(&st().regions, address, buffer, num_bytes);
}
inline void RC_CCONV server_call(const rc_api_request_t *req, rc_client_server_callback_t cb, void *cb_data, rc_client_t *)
{
    const std::string url = req->url ? req->url : "";
    const std::string post = req->post_data ? req->post_data : "";
    const std::string ctype = req->content_type ? req->content_type : "application/x-www-form-urlencoded";
    const bool is_post = req->post_data != nullptr;
    std::thread([url, post, ctype, is_post, cb, cb_data] {
        psplay::log::thread_enter("ra_http");
        std::string body;
        const int code = is_post ? psplay::http_post(url, ctype, post, body, "User-Agent: PSPlay/8.56 (PS5) rcheevos\r\n", 1 << 20)
                                 : psplay::http_get(url, body, 1 << 20);
        std::lock_guard<std::mutex> lk(st().mx);
        st().pending.push_back([body, code, cb, cb_data] {
            rc_api_server_response_t r;
            r.body = body.data();
            r.body_length = body.size();
            r.http_status_code = code < 0 ? RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR : code;
            cb(&r, cb_data);
        });
    }).detach();
}
inline void RC_CCONV on_event(const rc_client_event_t *e, rc_client_t *)
{
    if (e->type == RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED && e->achievement)
        note(std::string("\xF0\x9F\x8F\x86 ") + e->achievement->title + "  (" + std::to_string(e->achievement->points) + " points)");
    else if (e->type == RC_CLIENT_EVENT_GAME_COMPLETED)
        note("\xF0\x9F\x8F\x86 Every achievement of this game unlocked!");
    else if (e->type == RC_CLIENT_EVENT_SERVER_ERROR && e->server_error)
        PPL_W("ra", "server error: %s", e->server_error->error_message ? e->server_error->error_message : "?");
}
inline rc_client_t *client()
{
    State &s = st();
    if (!s.client)
    {
        s.client = rc_client_create(read_memory, server_call);
        rc_client_set_event_handler(s.client, on_event);
        rc_client_set_hardcore_enabled(s.client, 0); // softcore: save states / fast forward stay usable
    }
    return s.client;
}
// main thread, every frame: deliver server answers, notes to the caller
inline void tick(const std::function<void(const std::string &)> &show)
{
    std::deque<std::function<void()>> jobs;
    std::deque<std::string> notes;
    {
        std::lock_guard<std::mutex> lk(st().mx);
        jobs.swap(st().pending);
        notes.swap(st().notes);
    }
    for (auto &j : jobs) j();
    for (auto &n : notes) show(n);
}
} // namespace ra
} // namespace psplay
