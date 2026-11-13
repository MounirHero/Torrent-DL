// PS Play Native GL v7.15 - raccordo WebUI dell'ELF <-> app (vedi ppcore_webui_glue.cpp)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

extern "C"
{
#include "ppcore/pp_iptv.h"
}

namespace ppw
{
constexpr int kIptvMax = 2500; // PP_NET_MAX_IPTV dell'ELF

struct StoreRow
{
    std::string name, url, ver, cat, file;
    bool installed = false, update = false;
};
struct ShopRow
{
    std::string title, poster;
    long size = 0;
    std::vector<std::pair<std::string, std::string>> links; // nome mirror, url
};

// dal thread dell'app
void publish_store(std::vector<StoreRow> rows, int updates);
void publish_shop(std::vector<std::vector<ShopRow>> sections); // 0 PS5 .. 4 PS1
void publish_recent(std::vector<std::string> paths);
void publish_iptv(const pp_iptv_channel *ch, int n);
void set_accent(std::uint32_t argb);
std::vector<int> take_requests(); // indici Payload Store, -1 = aggiorna tutti

// v7.22: risolutore assistito (download bloccati da Cloudflare/captcha)
struct ResItem
{
    int id = 0;
    std::string label, url;
};
void publish_blocked(std::vector<ResItem> items);
std::vector<std::pair<int, std::string>> take_resolved(); // id, link diretto
// v8.79: web panel bridge - JSON snapshots by key and commands from the panel
void publish_json(const std::string &key, std::string json);
bool wanted(const char *key); // the panel asked for this key in the last 6 s
bool take_cmd(std::string &out);
} // namespace ppw
