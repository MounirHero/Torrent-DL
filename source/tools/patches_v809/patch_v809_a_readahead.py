# v8.09 (a): lettura in anticipo per i video dei torrent (fine dello stutter)
# Dalla prova: i video copiati in memoria sono fluidi, quelli dei torrent singhiozzano. Il disco
# va bene: e' il motore torrent che, scrivendo e verificando pezzi, rallenta le letture del player
# proprio quando servono. Ora per i file in /torrents/ FFmpeg non legge piu' dal disco ma da una
# scorta in memoria (32 MB) riempita da un thread dedicato a blocchi da 1 MB: il player non
# aspetta mai il disco, e i salti spostano la scorta sul nuovo punto.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

io.open(os.path.join(ROOT, 'src/psplay/readahead.hpp'), 'w', encoding='utf-8').write(r'''// v8.09: lettura in anticipo di un file locale in un thread dedicato (video dei torrent).
#pragma once
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>
extern "C" {
#include <libavformat/avio.h>
#include <libavutil/error.h>
}

namespace psplay
{
class ReadAhead
{
  public:
    static constexpr std::size_t kCap = 32u << 20;   // scorta
    static constexpr std::size_t kChunk = 1u << 20;  // lettura dal disco

    bool open(const std::string &path)
    {
        fd_ = ::open(path.c_str(), O_RDONLY);
        if (fd_ < 0) return false;
        struct stat st {};
        if (::fstat(fd_, &st) != 0) { ::close(fd_); fd_ = -1; return false; }
        size_ = static_cast<std::int64_t>(st.st_size);
        ring_.assign(kCap, 0);
        th_ = std::thread([this] { fill_loop(); });
        return true;
    }
    ~ReadAhead()
    {
        {
            std::lock_guard<std::mutex> lk(mx_);
            stop_ = true;
        }
        cv_.notify_all();
        if (th_.joinable()) th_.join();
        if (fd_ >= 0) ::close(fd_);
    }
    // FFmpeg: lettura dalla scorta (blocca solo se la scorta e' vuota)
    static int read_cb(void *opaque, std::uint8_t *buf, int n)
    {
        return static_cast<ReadAhead *>(opaque)->read(buf, n);
    }
    static std::int64_t seek_cb(void *opaque, std::int64_t off, int whence)
    {
        return static_cast<ReadAhead *>(opaque)->seek(off, whence);
    }

  private:
    int read(std::uint8_t *buf, int n)
    {
        std::unique_lock<std::mutex> lk(mx_);
        cv_.wait(lk, [&] { return stop_ || len_ > 0 || pos_ >= size_; });
        if (stop_) return AVERROR_EXIT;
        if (len_ == 0 && pos_ >= size_) return AVERROR_EOF;
        const std::size_t take = std::min<std::size_t>(static_cast<std::size_t>(n), len_);
        const std::size_t first = std::min(take, kCap - head_);
        std::memcpy(buf, ring_.data() + head_, first);
        if (take > first) std::memcpy(buf + first, ring_.data(), take - first);
        head_ = (head_ + take) % kCap;
        len_ -= take;
        pos_ += static_cast<std::int64_t>(take);
        cv_.notify_all();
        return static_cast<int>(take);
    }
    std::int64_t seek(std::int64_t off, int whence)
    {
        if (whence & AVSEEK_SIZE) return size_;
        whence &= ~AVSEEK_FORCE;
        std::lock_guard<std::mutex> lk(mx_);
        std::int64_t target = off;
        if (whence == SEEK_CUR) target = pos_ + off;
        else if (whence == SEEK_END) target = size_ + off;
        if (target < 0) return -1;
        // salto in avanti dentro la scorta: si consuma senza rileggere
        if (target >= pos_ && target < pos_ + static_cast<std::int64_t>(len_))
        {
            const std::size_t skip = static_cast<std::size_t>(target - pos_);
            head_ = (head_ + skip) % kCap;
            len_ -= skip;
            pos_ = target;
        }
        else
        {
            pos_ = target;   // fuori dalla scorta: si riparte da li'
            fill_pos_ = target;
            head_ = 0;
            len_ = 0;
            ++gen_;
        }
        cv_.notify_all();
        return target;
    }
    void fill_loop()
    {
        std::vector<std::uint8_t> chunk(kChunk);
        while (true)
        {
            std::int64_t at;
            std::uint64_t gen;
            {
                std::unique_lock<std::mutex> lk(mx_);
                cv_.wait(lk, [&] { return stop_ || (len_ + kChunk <= kCap && fill_pos_ < size_); });
                if (stop_) return;
                at = fill_pos_;
                gen = gen_;
            }
            const ssize_t r = ::pread(fd_, chunk.data(), kChunk, at);
            std::lock_guard<std::mutex> lk(mx_);
            if (gen != gen_) continue;             // c'e' stato un salto nel frattempo
            if (r <= 0) { fill_pos_ = size_; cv_.notify_all(); continue; }
            const std::size_t got = static_cast<std::size_t>(r);
            std::size_t tail = (head_ + len_) % kCap;
            const std::size_t first = std::min(got, kCap - tail);
            std::memcpy(ring_.data() + tail, chunk.data(), first);
            if (got > first) std::memcpy(ring_.data(), chunk.data() + first, got - first);
            len_ += got;
            fill_pos_ += static_cast<std::int64_t>(got);
            cv_.notify_all();
        }
    }

    int fd_ = -1;
    std::int64_t size_ = 0, pos_ = 0, fill_pos_ = 0;
    std::vector<std::uint8_t> ring_;
    std::size_t head_ = 0, len_ = 0;
    std::uint64_t gen_ = 0;
    bool stop_ = false;
    std::mutex mx_;
    std::condition_variable cv_;
    std::thread th_;
};
} // namespace psplay
''')

v = load('src/psplay/video_engine_ps5.hpp')
v = rep(v, '''    void demux()
    {
        fmt_ = avformat_alloc_context();
        fmt_->interrupt_callback.callback = &VideoPlayer::interrupt_cb;
        fmt_->interrupt_callback.opaque = this;''', '''    void demux()
    {
        fmt_ = avformat_alloc_context();
        fmt_->interrupt_callback.callback = &VideoPlayer::interrupt_cb;
        fmt_->interrupt_callback.opaque = this;
        // v8.09: i video dei torrent si leggono da una scorta in memoria (thread dedicato)
        if (url_.rfind("http", 0) != 0 && url_.find("/torrents/") != std::string::npos)
        {
            auto *ra = new ReadAhead();
            if (ra->open(url_))
            {
                const int bs = 256 << 10;
                auto *iobuf = static_cast<unsigned char *>(av_malloc(bs));
                avio_ = avio_alloc_context(iobuf, bs, 0, ra, &ReadAhead::read_cb, nullptr, &ReadAhead::seek_cb);
                if (avio_)
                {
                    ra_ = ra;
                    fmt_->pb = avio_;
                    fmt_->flags |= AVFMT_FLAG_CUSTOM_IO;
                    PPL_I("video", "lettura in anticipo attiva (32 MB) per %s", url_.c_str());
                }
                else
                {
                    av_free(iobuf);
                    delete ra;
                }
            }
            else
                delete ra;
        }''')
# chiusura: dopo avformat_close_input libera il contesto I/O e la scorta (2 punti)
v = rep(v, '''            set_error("nessuna traccia decodificabile");
            failed_ = true;
            opening_ = false;
            avformat_close_input(&fmt_);
            return;''', '''            set_error("nessuna traccia decodificabile");
            failed_ = true;
            opening_ = false;
            avformat_close_input(&fmt_);
            release_readahead(); // v8.09
            return;''')
v = rep(v, '''        avcodec_free_context(&sdec_);
        avformat_close_input(&fmt_);
        opened_ = false;''', '''        avcodec_free_context(&sdec_);
        avformat_close_input(&fmt_);
        release_readahead(); // v8.09
        opened_ = false;''')
# anche se l'apertura fallisce (avformat_open_input libera fmt_ ma non il nostro I/O)
v = rep(v, '''            failed_ = true;
            opening_ = false;
            return; // avformat_open_input libera fmt_ in caso di errore''', '''            failed_ = true;
            opening_ = false;
            release_readahead(); // v8.09
            return; // avformat_open_input libera fmt_ in caso di errore''')
v = rep(v, '''    AVFormatContext *fmt_ = nullptr;
''', '''    AVFormatContext *fmt_ = nullptr;
    AVIOContext *avio_ = nullptr;   // v8.09: I/O personalizzato (lettura in anticipo)
    ReadAhead *ra_ = nullptr;
    void release_readahead()
    {
        if (avio_)
        {
            av_freep(&avio_->buffer);
            avio_context_free(&avio_);
        }
        delete ra_;
        ra_ = nullptr;
    }
''')
if '#include "psplay/readahead.hpp"' not in v:
    v = v.replace('#include "psplay/plog.hpp"', '#include "psplay/plog.hpp"\n#include "psplay/readahead.hpp"', 1)
save('src/psplay/video_engine_ps5.hpp', v)
print('patch_v809_a_readahead: ok')
