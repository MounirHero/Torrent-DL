// v8.07: torrent nel servizio in background (ppdl v3) con ripiego sul motore interno.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include "psplay/download.hpp"
#include "psplay/plog.hpp"
extern "C" {
#include "ppcore/pp_bt_download.h"
}

namespace psplay
{
class BtRemote
{
  public:
    static BtRemote &get()
    {
        static BtRemote b;
        return b;
    }
    // il servizio gestisce i torrent solo se e' attivo e l'utente vuole il background
    bool remote() const { return BgDl::get().enabled() && BgDl::get().service_v3(); }

    // b47: the background service answers ERR when IT refuses (its three slots are busy, a bad link): that is the answer.
    // Before, an ERR also fell back to the in-app engine - the torrent then ran there, but the pages list the service's
    // slots, so it never showed up ("it did not start"). Only a service that does not answer falls back now.
    std::string last_error;
    int start_magnet(const std::string &magnet, const std::string &dir)
    {
        last_error.clear();
        if (!remote())
            return pp_bt_dl_start_magnet(magnet.c_str(), dir.c_str());
        std::string out;
        if (!BgDl::get().ask_public("TADD\t" + magnet + "\t" + dir, out))
        {
            PPL_W("torrent", "background service did not answer: the in-app engine starts it");
            return pp_bt_dl_start_magnet(magnet.c_str(), dir.c_str());
        }
        if (out.rfind("OK", 0) != 0)
        {
            last_error = "the background download service refused it (3 torrents active there?)";
            PPL_W("torrent", "background service: %s", out.c_str());
            return -1;
        }
        invalidate();
        return std::atoi(out.c_str() + 3);
    }
    int start_torrent_file(const std::string &path, const std::string &dir)
    {
        last_error.clear();
        if (!remote())
            return pp_bt_dl_start_torrent_file(path.c_str(), dir.c_str());
        std::string out;
        if (!BgDl::get().ask_public("TFILE\t" + path + "\t" + dir, out))
            return pp_bt_dl_start_torrent_file(path.c_str(), dir.c_str());
        if (out.rfind("OK", 0) != 0)
        {
            last_error = "the background download service refused it (3 torrents active there?)";
            return -1;
        }
        invalidate();
        return std::atoi(out.c_str() + 3);
    }
    int slot_status(int slot, pp_bt_dl_status *st)
    {
        if (!remote())
            return pp_bt_dl_slot_status(slot, st);
        refresh();
        std::lock_guard<std::mutex> lk(mx_);
        if (slot < 0 || slot >= 3 || !live_[slot])
            return -1;
        *st = cache_[slot];
        return 0;
    }
    const char *slot_stream_path(int slot)
    {
        if (!remote())
            return pp_bt_dl_slot_stream_path(slot);
        refresh();
        std::lock_guard<std::mutex> lk(mx_);
        if (slot < 0 || slot >= 3 || !live_[slot] || path_[slot].empty())
            return nullptr;
        return path_[slot].c_str();
    }
    void slot_pause(int slot, int on)
    {
        if (!remote()) { pp_bt_dl_slot_pause(slot, on); return; }
        std::string out;
        BgDl::get().ask_public("TPAUSE " + std::to_string(slot) + " " + std::to_string(on), out);
        invalidate();
    }
    void slot_stop(int slot)
    {
        if (!remote()) { pp_bt_dl_slot_stop(slot); return; }
        std::string out;
        BgDl::get().ask_public("TSTOP " + std::to_string(slot), out);
        invalidate();
    }
    void set_stream_pos(int slot, long long byte_pos)
    {
        if (!remote()) { pp_bt_dl_set_stream_pos(slot, byte_pos); return; }
        std::string out;
        BgDl::get().ask_public("TPOS " + std::to_string(slot) + " " + std::to_string(byte_pos / 1048576LL), out);
    }
    bool range_ready(int slot, long long off, long long len) // v8.11
    {
        if (!remote())
            return pp_bt_dl_range_ready(slot, off, len) != 0;
        std::string out;
        if (!BgDl::get().ask_public("TREADY " + std::to_string(slot) + " " + std::to_string(off) + " " +
                                    std::to_string(len), out))
            return true; // service unreachable: do not stall the player
        return !out.empty() && out[0] == '1';
    }
    void seed_pause(int on)
    {
        if (!remote()) { pp_bt_dl_seed_pause(on); return; }
        std::string out;
        BgDl::get().ask_public("TSEED " + std::to_string(on), out);
    }

  private:
    void invalidate() { last_ms_ = 0; }
    void refresh()
    {
        const long long now = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
        if (now - last_ms_ < 250 || busy_.exchange(true))
            return;
        last_ms_ = now;
        std::string out;
        const bool ok = BgDl::get().ask_public("TLIST", out);
        if (ok)
        {
            pp_bt_dl_status st[3];
            std::string pt[3];
            bool live[3] = {false, false, false};
            std::memset(st, 0, sizeof(st));
            std::size_t at = 0;
            while (at < out.size())
            {
                const std::size_t nl = out.find('\n', at);
                const std::string row = out.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                at = nl == std::string::npos ? out.size() : nl + 1;
                if (row.empty() || row == ".")
                    continue;
                std::vector<std::string> f;
                std::size_t p = 0;
                while (true)
                {
                    const std::size_t t = row.find('\t', p);
                    f.push_back(row.substr(p, t == std::string::npos ? std::string::npos : t - p));
                    if (t == std::string::npos) break;
                    p = t + 1;
                }
                if (f.size() < 9) continue;
                const int sl = std::atoi(f[0].c_str());
                if (sl < 0 || sl >= 3) continue;
                st[sl].status = std::atoi(f[1].c_str());
                st[sl].progress = std::atoi(f[2].c_str());
                st[sl].peers_connected = std::atoi(f[3].c_str());
                st[sl].ready_percent = std::atoi(f[4].c_str());
                st[sl].down_speed_kbps = static_cast<float>(std::atof(f[5].c_str()));
                if (!(st[sl].down_speed_kbps >= 0.0f && st[sl].down_speed_kbps < 1e7f)) st[sl].down_speed_kbps = 0.0f; // v9.65: nan / inf
                st[sl].paused = std::atoi(f[6].c_str());
                std::snprintf(st[sl].name, sizeof(st[sl].name), "%s", f[7].c_str());
                if (f.size() > 9)
                    std::snprintf(st[sl].error_msg, sizeof(st[sl].error_msg), "%s", f[9].c_str());
                std::snprintf(st[sl].stream_path, sizeof(st[sl].stream_path), "%s", f[8].c_str());
                pt[sl] = f[8];
                live[sl] = true;
            }
            std::lock_guard<std::mutex> lk(mx_);
            for (int i = 0; i < 3; ++i) { cache_[i] = st[i]; path_[i] = pt[i]; live_[i] = live[i]; }
        }
        busy_.store(false);
    }
    std::mutex mx_;
    std::atomic<bool> busy_{false};
    long long last_ms_ = 0;
    pp_bt_dl_status cache_[3]{};
    std::string path_[3];
    bool live_[3]{false, false, false};
};

inline int bt_start_magnet(const char *m, const char *d) { return BtRemote::get().start_magnet(m ? m : "", d ? d : ""); }
inline int bt_start_torrent_file(const char *p, const char *d) { return BtRemote::get().start_torrent_file(p ? p : "", d ? d : ""); }
inline int bt_slot_status(int s, pp_bt_dl_status *st) { return BtRemote::get().slot_status(s, st); }
inline const char *bt_slot_stream_path(int s) { return BtRemote::get().slot_stream_path(s); }
inline void bt_slot_pause(int s, int on) { BtRemote::get().slot_pause(s, on); }
inline void bt_slot_stop(int s) { BtRemote::get().slot_stop(s); }
inline void bt_set_stream_pos(int s, long long b) { BtRemote::get().set_stream_pos(s, b); }
inline void bt_seed_pause(int on) { BtRemote::get().seed_pause(on); }
} // namespace psplay
