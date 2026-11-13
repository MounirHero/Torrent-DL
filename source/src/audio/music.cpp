// ps5-homebrew-ui - Background music: a shuffled playlist of OGG Vorbis songs.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "audio/music.hpp"

#include "core/save_file.hpp"

#include "third_party/stb/vorbis.h"

#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "audio/dr_mp3.h"
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#include "audio/dr_flac.h"

#include "psplay/net.hpp"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <pthread.h>
#include <unistd.h>
#include <cstdlib>
#include <cstring>

namespace hui::audio
{

namespace
{

// Music is a backdrop: 40% level under everything else, before the Music
// slider in Settings.
constexpr float kBaseGain = 0.4f;
constexpr float kDuckSeconds = 2.5f;
constexpr float kDuckGain = 0.5f;     // -6 dB
constexpr float kGapSeconds = 1.5f;   // quiet breath between songs
constexpr std::size_t kAhead = 32768; // frames kept buffered (~0.7 s)
constexpr int kChunk = 2048;          // frames decoded per step
constexpr std::size_t kMaxSongs = 64;

bool comment_value(const stb_vorbis_comment &comments, const char *key, unsigned *value)
{
    const std::size_t length = std::strlen(key);
    for (int i = 0; i < comments.comment_list_length; ++i)
    {
        const char *entry = comments.comment_list[i];
        if (std::strncmp(entry, key, length) == 0 && entry[length] == '=')
        {
            *value = static_cast<unsigned>(std::strtoul(entry + length + 1, nullptr, 10));
            return true;
        }
    }
    return false;
}

// splitmix64: the shuffle needs no cryptographic quality, just a fresh order.
std::uint64_t next_random(std::uint64_t &state)
{
    std::uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

// ---------------- streaming HTTP (MP3) ----------------

struct HttpStream
{
    std::string url;
    std::string buf;
    std::size_t pos = 0;
    bool done = false;
    bool fail = false;
    bool stop = false;
    std::mutex mu;
    pthread_t th{};
    // demux MPEG-TS (HLS)
    std::string ts;      // residuo tra i pacchetti da 188 byte
    int pmt_pid = -1;
    int audio_pid = -1;
    bool audio_aac = false;
};

// accoda byte al buffer decodificabile (thread -> decoder)
static void hs_push(HttpStream *h, const char *data, std::size_t n)
{
    std::lock_guard<std::mutex> lk(h->mu);
    h->buf.append(data, n);
}

// payload TS -> elementary stream audio (PAT/PMT/PES minimi)
static void hls_feed_ts(HttpStream *h, const std::string &raw)
{
    h->ts += raw;
    std::size_t off = 0;
    while (off + 188 <= h->ts.size())
    {
        const auto *p = reinterpret_cast<const unsigned char *>(h->ts.data() + off);
        if (p[0] != 0x47)
        {
            ++off; // resync
            continue;
        }
        const int pid = ((p[1] & 0x1f) << 8) | p[2];
        const int afc = (p[3] >> 4) & 3;
        const bool pusi = (p[1] & 0x40) != 0;
        if (afc == 0 || afc == 2)
        {
            off += 188;
            continue;
        }
        std::size_t pay = 4;
        if (afc == 3)
        {
            pay += 1u + p[4];
            if (pay >= 188)
            {
                off += 188;
                continue;
            }
        }
        const unsigned char *pl = p + pay;
        const std::size_t plen = 188 - pay;
        if (pid == 0 && pusi && plen > 12)
        {
            // PAT: punta al PMT
            const unsigned char *t = pl + 1 + pl[0];
            if (t + 12 < pl + plen)
            {
                const int progs = (static_cast<int>(((t[5] & 0x0f) << 8) | t[6]) - 9) / 4;
                for (int i = 0; i < progs && t + 12 + i * 4 + 4 <= pl + plen; ++i)
                {
                    const unsigned char *e = t + 8 + i * 4;
                    const int pnum = (e[0] << 8) | e[1];
                    if (pnum != 0)
                    {
                        h->pmt_pid = ((e[2] & 0x1f) << 8) | e[3];
                        break;
                    }
                }
            }
        }
        else if (pid == h->pmt_pid && pusi && plen > 16)
        {
            // PMT: scegli la traccia audio (0x03/0x04 = MPEG audio)
            const unsigned char *t = pl + 1 + pl[0];
            if (t + 12 < pl + plen)
            {
                const int pil = ((t[10] & 0x0f) << 8) | t[11];
                const unsigned char *e = t + 12 + pil;
                const unsigned char *tend = pl + plen;
                while (e + 5 <= tend)
                {
                    const int st = e[0];
                    const int ep = ((e[1] & 0x1f) << 8) | e[2];
                    const int eil = ((e[3] & 0x0f) << 8) | e[4];
                    if (st == 0x03 || st == 0x04)
                        h->audio_pid = ep;
                    else if (st == 0x0f || st == 0x11)
                        h->audio_aac = true;
                    e += 5 + eil;
                }
            }
        }
        else if (pid == h->audio_pid && h->audio_pid >= 0)
        {
            if (pusi && plen > 9 && pl[0] == 0 && pl[1] == 0 && pl[2] == 1)
            {
                const std::size_t hl = 9u + pl[8];
                if (hl < plen)
                    hs_push(h, reinterpret_cast<const char *>(pl + hl), plen - hl);
            }
            else if (!pusi)
            {
                hs_push(h, reinterpret_cast<const char *>(pl), plen);
            }
        }
        off += 188;
    }
    if (off > 0)
        h->ts.erase(0, off);
}

static std::string hls_join(const std::string &base_in, const std::string &seg)
{
    if (seg.rfind("http", 0) == 0)
        return seg;
    std::string b = base_in;
    const std::size_t q = b.find('?');
    if (q != std::string::npos)
        b = b.substr(0, q);
    if (!seg.empty() && seg[0] == '/')
    {
        const std::size_t scheme = b.find("://");
        const std::size_t he = b.find('/', scheme == std::string::npos ? 0 : scheme + 3);
        return he == std::string::npos ? seg : b.substr(0, he) + seg;
    }
    const std::size_t sl = b.find_last_of('/');
    return sl == std::string::npos ? seg : b.substr(0, sl + 1) + seg;
}

static void *hls_thread(void *ud)
{
    HttpStream *h = static_cast<HttpStream *>(ud);
    std::vector<std::string> seen;
    std::string playlist_url = h->url;
    for (int round = 0; round < 100000; ++round)
    {
        {
            std::lock_guard<std::mutex> lk(h->mu);
            if (h->stop)
                break;
        }
        std::string pls;
        if (psplay::http_get(playlist_url, pls, 4 << 20) != 200)
        {
            if (round == 0)
                h->fail = true;
            break;
        }
        // playlist varianti: prendi il primo profilo
        const std::size_t vs = pls.find("#EXT-X-STREAM-INF");
        if (vs != std::string::npos)
        {
            const std::size_t nl = pls.find('\n', vs);
            if (nl != std::string::npos)
            {
                std::string line = pls.substr(nl + 1);
                line = line.substr(0, line.find('\n'));
                while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                    line.pop_back();
                playlist_url = hls_join(playlist_url, line);
                continue;
            }
            break;
        }
        const bool endlist = pls.find("#EXT-X-ENDLIST") != std::string::npos;
        // segmenti
        std::size_t at = 0;
        int new_segs = 0;
        while (true)
        {
            const std::size_t nl = pls.find('\n', at);
            std::string line = pls.substr(at, nl == std::string::npos ? nl : nl - at);
            at = nl == std::string::npos ? pls.size() : nl + 1;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                line.pop_back();
            if (line.empty() || line[0] == '#')
            {
                if (nl == std::string::npos)
                    break;
                continue;
            }
            const std::string seg = hls_join(playlist_url, line);
            bool dup = false;
            for (const auto &sv : seen)
                if (sv == seg)
                {
                    dup = true;
                    break;
                }
            if (dup)
            {
                if (nl == std::string::npos)
                    break;
                continue;
            }
            seen.push_back(seg);
            if (seen.size() > 800)
                seen.erase(seen.begin(), seen.begin() + 400);
            std::string data;
            if (psplay::http_get(seg, data, 64 << 20) != 200)
            {
                if (nl == std::string::npos)
                    break;
                continue;
            }
            ++new_segs;
            if (seg.find(".ts") != std::string::npos ||
                (data.size() > 188 && static_cast<unsigned char>(data[0]) == 0x47))
                hls_feed_ts(h, data);
            else
                hs_push(h, data.data(), data.size());
            {
                std::lock_guard<std::mutex> lk(h->mu);
                if (h->stop)
                    break;
                if (h->buf.size() >= (96u << 20))
                {
                    h->done = true;
                    return nullptr;
                }
            }
            if (nl == std::string::npos)
                break;
        }
        if (endlist)
            break;
        if (new_segs == 0 && round > 0)
            sleep(2);
    }
    h->done = true;
    return nullptr;
}

static void *hs_thread(void *ud)
{
    HttpStream *h = static_cast<HttpStream *>(ud);
    const psplay::Url u = psplay::split_url(h->url);
    if (!u.ok || u.https)
    {
        h->fail = true;
        return nullptr;
    }
    const int fd = psplay::tcp_connect(u.host, u.port, 6);
    if (fd < 0)
    {
        h->fail = true;
        return nullptr;
    }
    char head[640];
    std::snprintf(head, sizeof(head),
                  "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: PSPlay/3.0\r\n"
                  "Icy-MetaData: 0\r\nConnection: close\r\n\r\n",
                  u.path.c_str(), u.host.c_str());
    if (!psplay::send_all(fd, head, std::strlen(head)))
    {
        ::close(fd);
        h->fail = true;
        return nullptr;
    }
    // header HTTP/ICY fino a riga vuota
    std::string hdr;
    char c;
    while (hdr.size() < 4096)
    {
        const ssize_t r = ::recv(fd, &c, 1, 0);
        if (r <= 0)
        {
            ::close(fd);
            h->fail = true;
            return nullptr;
        }
        hdr += c;
        if (hdr.size() >= 4 && hdr.compare(hdr.size() - 4, 4, "\r\n\r\n") == 0)
            break;
    }
    {
        std::string first = hdr.substr(0, hdr.find('\n'));
        if (first.find(" 200") == std::string::npos &&
            first.find("ICY") == std::string::npos)
        {
            ::close(fd);
            h->fail = true;
            return nullptr;
        }
    }
    char chunk[16384];
    while (true)
    {
        {
            std::lock_guard<std::mutex> lk(h->mu);
            if (h->stop || h->buf.size() >= (96u << 20))
                break;
        }
        const ssize_t r = ::recv(fd, chunk, sizeof(chunk), 0);
        if (r <= 0)
            break;
        std::lock_guard<std::mutex> lk(h->mu);
        h->buf.append(chunk, static_cast<std::size_t>(r));
    }
    ::close(fd);
    h->done = true;
    return nullptr;
}

static std::size_t hs_read(void *ud, void *out, std::size_t n)
{
    HttpStream *h = static_cast<HttpStream *>(ud);
    for (int spins = 0; spins < 1600; ++spins) // attesa max ~8 s
    {
        {
            std::lock_guard<std::mutex> lk(h->mu);
            const std::size_t avail = h->buf.size() - h->pos;
            if (avail > 0)
            {
                const std::size_t take = avail < n ? avail : n;
                std::memcpy(out, h->buf.data() + h->pos, take);
                h->pos += take;
                return take;
            }
            if (h->done || h->fail || h->stop)
                return 0;
        }
        usleep(5000);
    }
    return 0;
}

static drmp3_bool32 hs_seek(void *, int, drmp3_seek_origin)
{
    return 0;
}

static drmp3_bool32 hs_tell(void *ud, drmp3_int64 *cursor)
{
    HttpStream *h = static_cast<HttpStream *>(ud);
    std::lock_guard<std::mutex> lk(h->mu);
    *cursor = static_cast<drmp3_int64>(h->pos);
    return 1;
}

} // namespace

MusicTrack::~MusicTrack()
{
    if (stream_ != nullptr)
    {
        auto *h = static_cast<HttpStream *>(stream_);
        {
            std::lock_guard<std::mutex> lk(h->mu);
            h->stop = true;
        }
        pthread_join(h->th, nullptr);
        delete h;
        stream_ = nullptr;
    }
    if (mp3_ != nullptr)
    {
        drmp3_uninit(static_cast<drmp3 *>(mp3_));
        std::free(mp3_);
    }
    if (flac_ != nullptr)
        drflac_close(static_cast<drflac *>(flac_));
    if (vorbis_ != nullptr)
        stb_vorbis_close(vorbis_);
}

std::string MusicTrack::open(std::string data)
{
    data_ = std::move(data);
    int error = 0;
    vorbis_ = stb_vorbis_open_memory(reinterpret_cast<const unsigned char *>(data_.data()),
                                     static_cast<int>(data_.size()), &error, nullptr);
    if (vorbis_ == nullptr)
    {
        // MP3 / FLAC via dr_libs (ricampionamento a 48 kHz in decode_dr)
        auto *mp3 = static_cast<drmp3 *>(std::calloc(1, sizeof(drmp3)));
        if (mp3 && drmp3_init_memory(mp3, data_.data(), data_.size(), nullptr))
        {
            mp3_ = mp3;
            src_rate_ = static_cast<int>(mp3->sampleRate);
            channels_ = mp3->channels;
            loop_start_ = 0;
            loop_end_ = static_cast<unsigned>(
                drmp3_get_pcm_frame_count(mp3));
            return loop_end_ ? std::string() : std::string("empty mp3");
        }
        std::free(mp3);
        auto *flac = drflac_open_memory(data_.data(), data_.size(), nullptr);
        if (flac)
        {
            flac_ = flac;
            src_rate_ = static_cast<int>(flac->sampleRate);
            channels_ = flac->channels;
            loop_start_ = 0;
            loop_end_ = static_cast<unsigned>(flac->totalPCMFrameCount);
            return loop_end_ ? std::string() : std::string("empty flac");
        }
        return "formato non supportato (ogg/mp3/flac)";
    }
    const stb_vorbis_info info = stb_vorbis_get_info(vorbis_);
    if (info.sample_rate != static_cast<unsigned>(kSampleRate))
        return "sample rate " + std::to_string(info.sample_rate) + " (need 48000)";
    if (info.channels < 1 || info.channels > 2)
        return std::to_string(info.channels) + " channels (need 1 or 2)";
    channels_ = info.channels;
    const unsigned total = stb_vorbis_stream_length_in_samples(vorbis_);
    if (total == 0)
        return "empty stream";
    loop_start_ = 0;
    loop_end_ = total;
    unsigned start = 0;
    unsigned length = 0;
    const stb_vorbis_comment comments = stb_vorbis_get_comment(vorbis_);
    if (comment_value(comments, "LOOPSTART", &start) && start < total)
    {
        loop_start_ = start;
        if (comment_value(comments, "LOOPLENGTH", &length) && length > 0)
            loop_end_ = std::min(total, start + length);
    }
    return {};
}

std::string MusicTrack::open_stream(const std::string &url)
{
    auto *h = new HttpStream();
    h->url = url;
    const bool hls = url.find(".m3u8") != std::string::npos;
    if (pthread_create(&h->th, nullptr, hls ? hls_thread : hs_thread, h) != 0)
    {
        delete h;
        return "thread non creato";
    }
    // attendi header + primi ~32 KB (max 10 s: HLS scarica il primo segmento)
    for (int i = 0; i < 2000; ++i)
    {
        {
            std::lock_guard<std::mutex> lk(h->mu);
            if (h->buf.size() >= 32768 || h->done)
                break;
        }
        if (h->fail)
            break;
        usleep(5000);
    }
    if (h->fail || h->buf.size() < 512)
    {
        const bool aac = h->audio_aac;
        {
            std::lock_guard<std::mutex> lk(h->mu);
            h->stop = true;
        }
        pthread_join(h->th, nullptr);
        delete h;
        return aac ? "stream HLS con audio AAC (non supportato)"
                   : "stream non raggiungibile";
    }
    stream_ = h;
    auto *mp3 = static_cast<drmp3 *>(std::calloc(1, sizeof(drmp3)));
    if (mp3 && drmp3_init(mp3, hs_read, hs_seek, hs_tell, nullptr, h, nullptr))
    {
        mp3_ = mp3;
        src_rate_ = static_cast<int>(mp3->sampleRate);
        channels_ = mp3->channels;
        loop_start_ = 0;
        loop_end_ = 0xffffffffu;
        return {};
    }
    std::free(mp3);
    {
        std::lock_guard<std::mutex> lk(h->mu);
        h->stop = true;
    }
    pthread_join(h->th, nullptr);
    delete h;
    stream_ = nullptr;
    return "stream non MP3 (video/HLS in integrazione)";
}

// ricampionamento lineare verso 48 kHz stereo per MP3/FLAC
bool MusicTrack::dr_refill()
{
    if (rs_eof_)
        return false;
    // compatta la finestra: butta i frame sorgente gia' consumati
    const unsigned used = static_cast<unsigned>(rs_pos_) > rs_begin_
                              ? static_cast<unsigned>(rs_pos_) - rs_begin_
                              : 0;
    if (used > 0)
    {
        const std::size_t keep = (rs_end_ - rs_begin_ - used) * 2;
        std::memmove(rs_buf_.data(), rs_buf_.data() + used * 2, keep * sizeof(float));
        rs_begin_ += used;
        rs_buf_.resize(keep);
    }
    std::vector<float> tmp(4096 * 2);
    unsigned long long got = 0;
    if (mp3_)
        got = drmp3_read_pcm_frames_f32(static_cast<drmp3 *>(mp3_), 4096, tmp.data());
    else if (flac_)
        got = drflac_read_pcm_frames_f32(static_cast<drflac *>(flac_), 4096, tmp.data());
    if (got == 0)
    {
        rs_eof_ = true;
        return false;
    }
    if (channels_ == 1)
        for (std::size_t i = 0; i < got; ++i)
        {
            rs_buf_.push_back(tmp[i]);
            rs_buf_.push_back(tmp[i]);
        }
    else
        rs_buf_.insert(rs_buf_.end(), tmp.begin(), tmp.begin() + got * 2);
    rs_end_ += static_cast<unsigned>(got);
    return true;
}

int MusicTrack::decode_dr(float *out, int frames)
{
    const double step = static_cast<double>(src_rate_) / 48000.0;
    int done = 0;
    while (done < frames)
    {
        const unsigned idx = static_cast<unsigned>(rs_pos_);
        if (idx + 1 >= rs_end_)
        {
            if (!dr_refill() && idx + 1 >= rs_end_)
                break;
        }
        const std::size_t a = (idx - rs_begin_) * 2;
        const float t = static_cast<float>(rs_pos_ - idx);
        out[done * 2 + 0] =
            rs_buf_[a] + (rs_buf_[a + 2] - rs_buf_[a]) * t;
        out[done * 2 + 1] =
            rs_buf_[a + 1] + (rs_buf_[a + 3] - rs_buf_[a + 1]) * t;
        rs_pos_ += step;
        ++done;
    }
    position_ += static_cast<unsigned>(done);
    return done;
}

int MusicTrack::decode(float *out, int frames)
{
    if (mp3_ != nullptr || flac_ != nullptr)
        return decode_dr(out, frames);
    int done = 0;
    int stalls = 0;
    while (done < frames)
    {
        if (position_ >= loop_end_)
        {
            if (!looping_)
                return done; // the song is over
            if (stb_vorbis_seek(vorbis_, loop_start_) == 0)
                return done;
            position_ = loop_start_;
        }
        const int want = static_cast<int>(
            std::min<unsigned>(static_cast<unsigned>(frames - done), loop_end_ - position_));
        scratch_.resize(static_cast<std::size_t>(want) * 2);
        const int got = stb_vorbis_get_samples_float_interleaved(vorbis_, channels_,
                                                                 scratch_.data(), want * channels_);
        if (channels_ == 1)
        {
            // Spread mono to both sides, back to front so nothing is overwritten.
            for (int k = got - 1; k >= 0; --k)
            {
                const float s = scratch_[static_cast<std::size_t>(k)];
                scratch_[static_cast<std::size_t>(k) * 2] = s;
                scratch_[static_cast<std::size_t>(k) * 2 + 1] = s;
            }
        }
        if (got <= 0)
        {
            // Past the real end (a LOOPLENGTH beyond the data): end or wrap now.
            if (!looping_ || ++stalls > 2)
                return done;
            position_ = loop_end_;
            continue;
        }
        stalls = 0;
        std::memcpy(out + static_cast<std::size_t>(done) * 2, scratch_.data(),
                    static_cast<std::size_t>(got) * 2 * sizeof(float));
        done += got;
        position_ += static_cast<unsigned>(got);
    }
    return done;
}

MusicPlayer::MusicPlayer() : buffer_(static_cast<std::size_t>(kChunk) * 2)
{
}

int MusicPlayer::init(Mixer &mixer, const std::string &directory, std::uint64_t seed)
{
    mixer_ = &mixer;
    directory_ = directory;
    mixer.attach_stream(0, &ring_);
    mixer.set_stream_gain(0, kBaseGain, 0.0f);
    mixer.set_stream_gain(1, 0.0f, 0.0f);

    for (const std::string &name : save::list_files(directory))
    {
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".ogg") == 0 &&
            playlist_.size() < kMaxSongs)
            playlist_.push_back(name.substr(0, name.size() - 4));
    }
    // A fresh order every launch: sort first so the seed alone decides it.
    std::sort(playlist_.begin(), playlist_.end());
    std::uint64_t state = seed;
    for (std::size_t i = playlist_.size(); i > 1; --i)
        std::swap(playlist_[i - 1], playlist_[next_random(state) % i]);
    return static_cast<int>(playlist_.size());
}

bool MusicPlayer::play_file(Mixer &mixer, const std::string &path)
{
    std::string data;
    if (!save::read_file(path, &data, 32u << 20))
        return false;
    auto track = std::make_unique<MusicTrack>();
    if (!track->open(std::move(data)).empty())
        return false;
    track->set_looping(false);
    track_ = std::move(track);
    current_ = path.substr(path.find_last_of('/') + 1);
    failures_ = 0;
    gap_frames_ = 0;
    paused_ = false;
    mixer_ = &mixer;
    if (!mixer.swap_stream(1, &ring_))
        mixer.attach_stream(1, &ring_);
    mixer.set_stream_gain(1, 1.0f, 0.05f); // v7.19: lo slot 1 partiva e restava a volume 0
    return true;
}

bool MusicPlayer::play_stream(Mixer &mixer, const std::string &url,
                              const std::string &name)
{
    auto track = std::make_unique<MusicTrack>();
    if (!track->open_stream(url).empty())
        return false;
    track->set_looping(false);
    track_ = std::move(track);
    current_ = name.empty() ? url : name;
    failures_ = 0;
    gap_frames_ = 0;
    paused_ = false;
    mixer_ = &mixer;
    if (!mixer.swap_stream(1, &ring_))
        mixer.attach_stream(1, &ring_);
    mixer.set_stream_gain(1, 1.0f, 0.05f); // v7.19: lo slot 1 partiva e restava a volume 0
    return true;
}

void MusicPlayer::stop_file(Mixer &mixer)
{
    track_.reset();
    current_.clear();
    mixer.swap_stream(1, nullptr);
}

bool MusicPlayer::next_song()
{
    track_.reset();
    current_.clear();
    while (!playlist_.empty() && failures_ < static_cast<int>(playlist_.size()))
    {
        const std::string name = playlist_[next_];
        next_ = (next_ + 1) % playlist_.size();
        std::string data;
        auto track = std::make_unique<MusicTrack>();
        std::string error = "unreadable";
        if (save::read_file(directory_ + "/" + name + ".ogg", &data, 32u << 20))
            error = track->open(std::move(data));
        if (error.empty())
        {
            track->set_looping(false);
            track_ = std::move(track);
            current_ = name;
            failures_ = 0;
            return true;
        }
        std::fprintf(stderr, "[HUI] music %s skipped: %s\n", name.c_str(), error.c_str());
        ++failures_;
    }
    return false;
}

void MusicPlayer::duck()
{
    duck_ = kDuckSeconds;
    apply_gain(0.15f);
}

void MusicPlayer::apply_gain(float seconds)
{
    if (mixer_ != nullptr)
        mixer_->set_stream_gain(0, kBaseGain * (duck_ > 0.0f ? kDuckGain : 1.0f), seconds);
}

void MusicPlayer::pump(float dt)
{
    if (mixer_ == nullptr || (playlist_.empty() && !track_) || paused_)
        return;
    if (duck_ > 0.0f)
    {
        duck_ -= dt;
        if (duck_ <= 0.0f)
            apply_gain(0.8f); // swell back
    }
    // Keep the ring about 0.7 s ahead: the song, then a breath of silence,
    // then the next song, forever.
    while (ring_.available() < kAhead)
    {
        const int room = static_cast<int>(std::min<std::size_t>(kChunk, ring_.space()));
        if (room <= 0)
            break;
        if (gap_frames_ > 0)
        {
            const int frames = std::min(room, gap_frames_);
            std::fill(buffer_.begin(), buffer_.begin() + frames * 2, 0.0f);
            ring_.write(buffer_.data(), static_cast<std::size_t>(frames));
            gap_frames_ -= frames;
            continue;
        }
        if (!track_ && !next_song())
            break; // nothing playable
        const int got = track_->decode(buffer_.data(), room);
        if (got > 0)
            ring_.write(buffer_.data(), static_cast<std::size_t>(got));
        if (got < room)
        {
            // The song ended: pause briefly, then the next one.
            track_.reset();
            gap_frames_ = static_cast<int>(kGapSeconds * static_cast<float>(kSampleRate));
        }
    }
}

} // namespace hui::audio
