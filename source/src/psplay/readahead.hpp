// v8.09: lettura in anticipo di un file locale in un thread dedicato (video dei torrent).
#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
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
// v8.11: answers "is [off, off+len) of this file already downloaded?" (set by the app; unset = yes)
inline std::function<bool(const std::string &, std::int64_t, std::size_t)> g_range_ready;

class ReadAhead
{
  public:
    static constexpr std::size_t kCap = 32u << 20;   // scorta
    static constexpr std::size_t kChunk = 1u << 20;  // lettura dal disco

    bool open(const std::string &path)
    {
        if (th_.joinable())   // v1.005 b38: a second open() on the same object - assigning a running std::thread aborts the app
        {
            { std::lock_guard<std::mutex> lk(mx_); stop_ = true; }
            cv_.notify_all();
            th_.join();
            { std::lock_guard<std::mutex> lk(mx_); stop_ = false; }
        }
        if (fd_ >= 0) { ::close(fd_); fd_ = -1; }
        path_ = path;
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
            // v8.11: a torrent still downloading: wait until this chunk exists on disk
            if (g_range_ready && !g_range_ready(path_, at, kChunk))
            {
                std::unique_lock<std::mutex> lk(mx_);
                waiting_ = true;
                cv_.wait_for(lk, std::chrono::milliseconds(250), [&] { return stop_ || gen != gen_; });
                continue;
            }
            waiting_ = false;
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

  public:
    bool waiting() const { return waiting_; } // v8.11: buffering for missing pieces

  private:
    std::string path_;
    std::atomic<bool> waiting_{false};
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
