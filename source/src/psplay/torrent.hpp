// Motore BitTorrent minimale per PS Play.
// Supporta .torrent single-file: bencode, announce tracker HTTP/HTTPS,
// handshake peer TCP, download sequenziale dei pezzi con verifica SHA1.
// Un download alla volta, su thread dedicato.
#pragma once

#include "psplay/net.hpp"
#include "psplay/magnet.hpp"

#include <mbedtls/sha1.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>
#include <cstring>
#include <mutex>
#include <pthread.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace psplay
{

struct TorrentStatus
{
    std::atomic<bool> active{false};
    std::atomic<int> percent{0};
    std::atomic<int> peers{0};
    std::atomic<unsigned long long> done_bytes{0};
    std::atomic<unsigned long long> total_bytes{0};
    std::mutex mu;
    std::string phase; // "tracker", "peer", "download", "completo", "errore"
    std::string name;
    std::string error;
    std::string out_path; // v6.6: file in download (per lo stream mentre scarica)
};

inline TorrentStatus g_torrent;
inline std::atomic<bool> g_torrent_stop{false};

// ---------------- bencode minimale ----------------

inline bool ben_skip(const std::string &b, std::size_t &p)
{
    if (p >= b.size())
        return false;
    const char c = b[p];
    if (c == 'i')
    {
        const std::size_t e = b.find('e', p);
        if (e == std::string::npos)
            return false;
        p = e + 1;
        return true;
    }
    if (c == 'l' || c == 'd')
    {
        ++p;
        while (p < b.size() && b[p] != 'e')
            if (!ben_skip(b, p))
                return false;
        if (p >= b.size())
            return false;
        ++p;
        return true;
    }
    if (c >= '0' && c <= '9')
    {
        const std::size_t colon = b.find(':', p);
        if (colon == std::string::npos)
            return false;
        const long long len = std::atoll(b.substr(p, colon - p).c_str());
        p = colon + 1 + static_cast<std::size_t>(len);
        return p <= b.size();
    }
    return false;
}

inline bool ben_str(const std::string &b, std::size_t &p, std::string &out)
{
    if (p >= b.size() || b[p] < '0' || b[p] > '9')
        return false;
    const std::size_t colon = b.find(':', p);
    if (colon == std::string::npos)
        return false;
    const long long len = std::atoll(b.substr(p, colon - p).c_str());
    if (len < 0 || colon + 1 + static_cast<std::size_t>(len) > b.size())
        return false;
    out = b.substr(colon + 1, static_cast<std::size_t>(len));
    p = colon + 1 + static_cast<std::size_t>(len);
    return true;
}

inline bool ben_int(const std::string &b, std::size_t &p, long long &out)
{
    if (p >= b.size() || b[p] != 'i')
        return false;
    const std::size_t e = b.find('e', p);
    if (e == std::string::npos)
        return false;
    out = std::atoll(b.substr(p + 1, e - p - 1).c_str());
    p = e + 1;
    return true;
}

// ---------------- torrent ----------------

struct TorrentJob
{
    std::string path;
    std::string out_dir;
};

inline std::string sha1_bin(const void *data, std::size_t len)
{
    unsigned char out[20];
    mbedtls_sha1_context ctx;
    mbedtls_sha1_init(&ctx);
    mbedtls_sha1_starts(&ctx);
    mbedtls_sha1_update(&ctx, reinterpret_cast<const unsigned char *>(data), len);
    mbedtls_sha1_finish(&ctx, out);
    mbedtls_sha1_free(&ctx);
    return std::string(reinterpret_cast<char *>(out), 20);
}

inline void tor_set(const char *phase, const char *err = "")
{
    std::lock_guard<std::mutex> lk(g_torrent.mu);
    g_torrent.phase = phase;
    if (err && *err)
        g_torrent.error = err;
}

inline bool tor_recv_all(int fd, void *out, std::size_t n)
{
    auto *p = static_cast<unsigned char *>(out);
    std::size_t got = 0;
    while (got < n)
    {
        if (g_torrent_stop.load())
            return false;
        const ssize_t r = ::recv(fd, p + got, n - got, 0);
        if (r <= 0)
            return false;
        got += static_cast<std::size_t>(r);
    }
    return true;
}

inline void tor_phase(const char *phase)
{
    tor_set(phase);
}

inline void *torrent_thread(void *ud)
{
    auto *job = static_cast<TorrentJob *>(ud);
    // magnet: risolvi prima i metadata via DHT + ut_metadata
    if (job->path.compare(0, 7, "magnet:") == 0)
    {
        std::string resolved;
        if (!magnet_resolve(job->path, job->out_dir, resolved, tor_phase, g_torrent_stop))
        {
            tor_set("error", g_torrent_stop.load() ? "annullato" : "magnet not resolved");
            g_torrent.active = false;
            delete job;
            return nullptr;
        }
        job->path = resolved;
    }
    std::string raw;
    {
        FILE *f = std::fopen(job->path.c_str(), "rb");
        if (!f)
        {
            tor_set("error", "file .torrent illeggibile");
            g_torrent.active = false;
            delete job;
            return nullptr;
        }
        char buf[65536];
        std::size_t r;
        while ((r = std::fread(buf, 1, sizeof(buf), f)) > 0 && raw.size() < (8u << 20))
            raw.append(buf, r);
        std::fclose(f);
    }
    // announce
    std::string announce;
    {
        std::size_t p = raw.find("8:announce");
        if (p != std::string::npos)
            p += 10;
        if (p == std::string::npos || !ben_str(raw, p, announce))
            announce.clear(); // magnet risolti: nessun tracker, solo peer DHT
    }
    // info dict: intervallo esatto per l'info_hash
    std::size_t is = raw.find("4:info");
    if (is == std::string::npos)
    {
        tor_set("error", "info assente");
        g_torrent.active = false;
        delete job;
        return nullptr;
    }
    is += 6;
    std::size_t ie = is;
    if (!ben_skip(raw, ie))
    {
        tor_set("error", "bencode corrotto");
        g_torrent.active = false;
        delete job;
        return nullptr;
    }
    const std::string info_hash = sha1_bin(raw.data() + is, ie - is);
    // campi dell'info dict
    std::string name = "download.bin", pieces;
    long long piece_len = 0, total = 0;
    {
        std::size_t p = is + 1; // dentro il dict
        while (p < ie && raw[p] != 'e')
        {
            std::string key;
            if (!ben_str(raw, p, key))
                break;
            if (key == "name")
                ben_str(raw, p, name);
            else if (key == "piece length")
                ben_int(raw, p, piece_len);
            else if (key == "pieces")
                ben_str(raw, p, pieces);
            else if (key == "length")
                ben_int(raw, p, total);
            else if (!ben_skip(raw, p))
                break;
        }
    }
    if (piece_len <= 0 || total <= 0 || pieces.size() % 20 != 0)
    {
        tor_set("error", "torrent not single-file or corrupted");
        g_torrent.active = false;
        delete job;
        return nullptr;
    }
    for (char &c : name)
        if (c == '/' || c == '\\')
            c = '_';
    const int npieces = static_cast<int>(pieces.size() / 20);
    {
        std::lock_guard<std::mutex> lk(g_torrent.mu);
        g_torrent.name = name;
    }
    g_torrent.total_bytes = static_cast<unsigned long long>(total);
    tor_set("tracker");
    // announce al tracker (se presente)
    std::vector<std::pair<std::string, int>> peers;
    if (!announce.empty())
    {
        std::string enc_hash;
        for (unsigned char c : info_hash)
        {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            enc_hash += hex;
        }
        std::string url = announce;
        url += (announce.find('?') == std::string::npos) ? '?' : '&';
        url += "info_hash=" + enc_hash;
        url += "&peer_id=-PS3000-";
        for (int i = 0; i < 12; ++i)
            url += static_cast<char>('0' + (std::rand() % 10));
        url += "&port=2125&uploaded=0&downloaded=0&left=" + std::to_string(total) +
               "&compact=1&event=started";
        std::string resp;
        if (http_get(url, resp, 2 << 20) != 200)
            resp.clear(); // fallback: peer DHT
        std::size_t pp = resp.find("5:peers");
        if (pp != std::string::npos)
        {
            std::string blob;
            pp += 7;
            if (ben_str(resp, pp, blob))
                for (std::size_t i = 0; i + 6 <= blob.size() && peers.size() < 40; i += 6)
                {
                    const auto *e = reinterpret_cast<const unsigned char *>(blob.data() + i);
                    char ip[24];
                    std::snprintf(ip, sizeof(ip), "%u.%u.%u.%u", e[0], e[1], e[2], e[3]);
                    const int port = (e[4] << 8) | e[5];
                    if (port > 0)
                        peers.push_back({ip, port});
                }
        }
    }
    // magnet o tracker vuoto: peer DHT (cache di magnet_resolve, poi ricerca fresca)
    if (peers.empty() && !magnet_peer_cache().empty())
    {
        peers = magnet_peer_cache();
        magnet_peer_cache().clear();
    }
    if (peers.empty())
    {
        tor_set("dht: searching peers");
        dht_get_peers(info_hash, peers, 90, g_torrent_stop);
    }
    if (peers.empty())
    {
        tor_set("error", "no peers");
        g_torrent.active = false;
        delete job;
        return nullptr;
    }
    g_torrent.peers = static_cast<int>(peers.size());
    // file di output
    const std::string out_path = job->out_dir + "/" + name;
    {
        std::lock_guard<std::mutex> lk(g_torrent.mu);
        g_torrent.out_path = out_path;
    }
    {
        std::lock_guard<std::mutex> lk(g_torrent.mu);
        g_torrent.out_path = out_path;
    }
    {
        std::lock_guard<std::mutex> lk(g_torrent.mu);
        g_torrent.out_path = out_path;
    }
    {
        std::lock_guard<std::mutex> lk(g_torrent.mu);
        g_torrent.out_path = out_path;
    }
    {
        std::lock_guard<std::mutex> lk(g_torrent.mu);
        g_torrent.out_path = out_path;
    }
    ::mkdir(job->out_dir.c_str(), 0755);
    FILE *out = std::fopen(out_path.c_str(), "wb");
    if (!out)
    {
        tor_set("error", "cannot create the file");
        g_torrent.active = false;
        delete job;
        return nullptr;
    }
    std::vector<unsigned char> have(static_cast<std::size_t>(npieces), 0);
    int next_piece = 0;
    tor_set("peer");
    // un peer alla volta, download sequenziale
    for (const auto &pr : peers)
    {
        if (g_torrent_stop.load())
            break;
        const int fd = tcp_connect(pr.first, pr.second, 8);
        if (fd < 0)
            continue;
        // handshake
        std::string hs;
        hs += static_cast<char>(19);
        hs += "BitTorrent protocol";
        hs.append(8, '\0');
        hs += info_hash;
        hs += "-PS3000-";
        for (int i = 0; i < 12; ++i)
            hs += static_cast<char>('0' + (std::rand() % 10));
        bool peer_ok = false;
        bool choked = true;
        if (send_all(fd, hs.data(), hs.size()))
        {
            char rsp[68];
            if (tor_recv_all(fd, rsp, 68) && rsp[0] == 19 &&
                std::memcmp(rsp + 28, info_hash.data(), 20) == 0)
            {
                // interested
                const char im[5] = {0, 0, 0, 1, 2};
                if (send_all(fd, im, 5))
                    peer_ok = true;
            }
        }
        // stato del pezzo corrente
        std::string piece_buf;
        unsigned piece_begin = 0;
        unsigned outstanding = 0;
        const unsigned kBlock = 16384;
        int idle_rounds = 0;
        while (peer_ok && !g_torrent_stop.load())
        {
            if (next_piece >= npieces)
                break;
            // richiedi blocchi del pezzo corrente
            if (!choked && outstanding < 8)
            {
                const unsigned plen = static_cast<unsigned>(
                    std::min<long long>(piece_len, total - static_cast<long long>(next_piece) * piece_len));
                if (piece_begin < plen)
                {
                    unsigned char rq[17] = {0, 0, 0, 13, 6};
                    auto put32 = [&](int off, unsigned v) {
                        rq[off] = static_cast<unsigned char>((v >> 24) & 0xff);
                        rq[off + 1] = static_cast<unsigned char>((v >> 16) & 0xff);
                        rq[off + 2] = static_cast<unsigned char>((v >> 8) & 0xff);
                        rq[off + 3] = static_cast<unsigned char>(v & 0xff);
                    };
                    put32(5, static_cast<unsigned>(next_piece));
                    put32(9, piece_begin);
                    put32(13, std::min(kBlock, plen - piece_begin));
                    if (!send_all(fd, rq, 17))
                        break;
                    piece_begin += std::min(kBlock, plen - piece_begin);
                    ++outstanding;
                    continue;
                }
                else if (outstanding == 0)
                {
                    // pezzo completo: verifica e scrivi
                    const std::string h = sha1_bin(piece_buf.data(), piece_buf.size());
                    if (h == pieces.substr(static_cast<std::size_t>(next_piece) * 20, 20))
                    {
                        std::fseek(out, static_cast<long>(static_cast<long long>(next_piece) * piece_len),
                                   SEEK_SET);
                        std::fwrite(piece_buf.data(), 1, piece_buf.size(), out);
                        std::fflush(out);
                        have[static_cast<std::size_t>(next_piece)] = 1;
                        g_torrent.done_bytes =
                            g_torrent.done_bytes.load() + piece_buf.size();
                        g_torrent.percent = static_cast<int>(
                            (100ULL * g_torrent.done_bytes.load()) /
                            g_torrent.total_bytes.load());
                        tor_set("download");
                    }
                    ++next_piece;
                    piece_buf.clear();
                    piece_begin = 0;
                    idle_rounds = 0;
                    continue;
                }
            }
            // leggi un messaggio
            unsigned char mh[4];
            if (!tor_recv_all(fd, mh, 4))
                break;
            const unsigned mlen =
                (mh[0] << 24) | (mh[1] << 16) | (mh[2] << 8) | mh[3];
            if (mlen == 0 || mlen > (2u << 20))
            {
                if (mlen == 0)
                    continue; // keep-alive
                break;
            }
            std::string msg(mlen, '\0');
            if (!tor_recv_all(fd, msg.data(), mlen))
                break;
            const int id = static_cast<unsigned char>(msg[0]);
            if (id == 0)
                choked = true;
            else if (id == 1)
                choked = false;
            else if (id == 7 && mlen >= 9)
            {
                // piece: index, begin, block
                const auto *d = reinterpret_cast<const unsigned char *>(msg.data());
                const unsigned bidx = (d[1] << 24) | (d[2] << 16) | (d[3] << 8) | d[4];
                const unsigned bbeg = (d[5] << 24) | (d[6] << 16) | (d[7] << 8) | d[8];
                const unsigned blen = mlen - 9;
                if (static_cast<int>(bidx) == next_piece)
                {
                    if (piece_buf.size() < bbeg + blen)
                        piece_buf.resize(bbeg + blen);
                    std::memcpy(piece_buf.data() + bbeg, d + 9, blen);
                    if (outstanding > 0)
                        --outstanding;
                    idle_rounds = 0;
                }
            }
            if (++idle_rounds > 400)
                break; // peer lento/muto
        }
        ::close(fd);
        if (next_piece >= npieces)
            break;
    }
    std::fclose(out);
    if (next_piece >= npieces)
    {
        tor_set("completo");
        g_torrent.percent = 100;
    }
    else
    {
        tor_set("error", g_torrent_stop.load() ? "annullato" : "peers esauriti");
        ::remove(out_path.c_str());
    }
    g_torrent.active = false;
    delete job;
    return nullptr;
}

inline bool torrent_start(const std::string &torrent_path, const std::string &out_dir)
{
    if (g_torrent.active.load())
        return false;
    auto *job = new TorrentJob{torrent_path, out_dir};
    g_torrent_stop = false;
    g_torrent.active = true;
    g_torrent.percent = 0;
    g_torrent.done_bytes = 0;
    g_torrent.total_bytes = 0;
    g_torrent.peers = 0;
    {
        std::lock_guard<std::mutex> lk(g_torrent.mu);
        g_torrent.phase = "lettura";
        g_torrent.error.clear();
        g_torrent.name.clear();
    }
    pthread_t th;
    if (pthread_create(&th, nullptr, torrent_thread, job) != 0)
    {
        g_torrent.active = false;
        delete job;
        return false;
    }
    pthread_detach(th);
    return true;
}

inline void torrent_cancel()
{
    g_torrent_stop = true;
}

} // namespace psplay
