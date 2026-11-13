// PS Play v9.52: http(s) streams read through libcurl instead of FFmpeg's own http/tls.
// v9.51 console log: Cloudflare-hosted streams (FSL = r2.cloudflarestorage.com presigned links, gpdl.hubcloud.ist)
// failed in FFmpeg with "Input/output error" ~90 ms after DNS, while the same links downloaded fine through libcurl
// (ppdl). A background thread runs the transfer (Range: bytes=pos-) into a 16 MB ring; FFmpeg reads from it through
// a custom AVIOContext; a seek restarts the transfer at the new offset. Redirects followed, browser user agent,
// PS Play's CA bundle.
#pragma once
#include <curl/curl.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <strings.h>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <pthread.h>
#include <vector>
extern "C" {
#include <libavformat/avio.h>
#include <libavutil/error.h>
}
#include "psplay/plog.hpp"
#include "psplay/url_auth.hpp" // v10.02
#include <mbedtls/aes.h>         // v10.02: MEGA streams (AES-CTR)

namespace psplay
{
class CurlIO
{
  public:
    static constexpr std::size_t kCap = 32u << 20; // v9.69: 32 MB ring (was 16)
    ~CurlIO() { stop(); }
    const std::atomic<bool> *intr = nullptr; // the player's stop flag: reads give up when it is set
    bool open(const std::string &url, const std::string &ua)
    {
        url_ = url;
        ua_ = ua;
        buf_.resize(kCap);
        start(0);
        /* wait for the first answer (headers or error), up to 15 s */
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::seconds(15), [&] { return got_headers_ || done_; });
        if (!got_headers_ || status_ >= 400)
        {
            PPL_W("video", "curl io: %s -> HTTP %ld curl %d", url_.substr(0, 120).c_str(), status_, cres_);
            return false;
        }
        return true;
    }
    static int read_cb(void *op, uint8_t *dst, int size)
    {
        auto *s = static_cast<CurlIO *>(op);
        std::unique_lock<std::mutex> lk(s->mu_);
        while (!s->cv_.wait_for(lk, std::chrono::milliseconds(200), [&] { return s->fill_ > 0 || s->done_ || s->abort_; }))
            if (s->intr && s->intr->load())
                return AVERROR_EXIT;
        if (s->fill_ == 0)
            return s->cres_ == CURLE_OK || s->cres_ == CURLE_WRITE_ERROR ? AVERROR_EOF : AVERROR(EIO);
        int n = 0;
        while (n < size && s->fill_ > 0)
        {
            const std::size_t chunk = std::min<std::size_t>({static_cast<std::size_t>(size - n), s->fill_, kCap - s->head_});
            std::memcpy(dst + n, s->buf_.data() + s->head_, chunk);
            s->head_ = (s->head_ + chunk) % kCap;
            s->fill_ -= chunk;
            n += static_cast<int>(chunk);
        }
        s->pos_ += n;
        s->cv_.notify_all();
        return n;
    }
    static int64_t seek_cb(void *op, int64_t off, int whence)
    {
        auto *s = static_cast<CurlIO *>(op);
        if (whence & AVSEEK_SIZE)
            return s->size_ > 0 ? s->size_ : -1;
        whence &= ~AVSEEK_FORCE;
        int64_t to = whence == SEEK_SET ? off : whence == SEEK_CUR ? s->pos_ + off : whence == SEEK_END && s->size_ > 0 ? s->size_ + off : -1;
        if (to < 0 || (s->size_ > 0 && to > s->size_))
            return -1;
        {
            /* small forward seek inside what is already buffered */
            std::lock_guard<std::mutex> lk(s->mu_);
            if (to >= s->pos_ && static_cast<std::size_t>(to - s->pos_) <= s->fill_)
            {
                const std::size_t skip = static_cast<std::size_t>(to - s->pos_);
                s->head_ = (s->head_ + skip) % kCap;
                s->fill_ -= skip;
                s->pos_ = to;
                s->cv_.notify_all();
                return to;
            }
        }
        s->stop();
        s->start(to);
        return to;
    }

  private:
    void start(int64_t from)
    {
        abort_ = false;
        done_ = false;
        got_headers_ = false;
        head_ = tail_ = fill_ = 0;
        pos_ = from;
        status_ = 0;
        cres_ = CURLE_OK;
        from_ = from;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 512 * 1024);
        th_ok_ = pthread_create(&th_, &at, &CurlIO::thunk, this) == 0;
        pthread_attr_destroy(&at);
        if (!th_ok_)
        {
            std::lock_guard<std::mutex> lk(mu_);
            cres_ = CURLE_FAILED_INIT;
            done_ = true;
        }
    }
    void stop()
    {
        {
            std::lock_guard<std::mutex> lk(mu_);
            abort_ = true;
            cv_.notify_all();
        }
        if (th_ok_)
        {
            pthread_join(th_, nullptr);
            th_ok_ = false;
        }
    }
    static void *thunk(void *self)
    {
        static_cast<CurlIO *>(self)->run(static_cast<CurlIO *>(self)->from_);
        return nullptr;
    }
    static size_t hdr_cb(char *p, size_t s, size_t n, void *u)
    {
        auto *self = static_cast<CurlIO *>(u);
        const std::string line(p, s * n);
        if (line.rfind("HTTP/", 0) == 0)
            self->status_ = std::atol(line.c_str() + line.find(' ') + 1);
        if (line.size() > 14 && strncasecmp(line.c_str(), "content-range:", 14) == 0)
        {
            const std::size_t slash = line.rfind('/');
            if (slash != std::string::npos && line[slash + 1] != '*')
                self->size_ = std::atoll(line.c_str() + slash + 1);
        }
        else if (line.size() > 15 && strncasecmp(line.c_str(), "content-length:", 15) == 0 && self->size_ <= 0 &&
                 self->pos_ == 0)
            self->size_ = std::atoll(line.c_str() + 15);
        if (line == "\r\n" && self->status_ >= 200 && (self->status_ < 300 || self->status_ >= 400))
        {
            std::lock_guard<std::mutex> lk(self->mu_);
            self->got_headers_ = true;
            self->cv_.notify_all();
        }
        return s * n;
    }
    // v10.02: AES-CTR keystream at an absolute offset (MEGA: counter = nonce(8) || block index (64-bit big endian))
    void ctr_apply(unsigned char *d, std::size_t len)
    {
        std::size_t i = 0;
        while (i < len)
        {
            const long long off = wpos_ + static_cast<long long>(i);
            const unsigned long long blk = static_cast<unsigned long long>(off) / 16u;
            unsigned char ctrb[16], ks[16];
            std::memcpy(ctrb, ctr_.nonce, 8);
            for (int b = 0; b < 8; ++b) ctrb[8 + b] = static_cast<unsigned char>(blk >> (56 - 8 * b));
            mbedtls_aes_crypt_ecb(&aes_, MBEDTLS_AES_ENCRYPT, ctrb, ks);
            for (std::size_t k = static_cast<std::size_t>(off % 16); k < 16 && i < len; ++k, ++i) d[i] ^= ks[k];
        }
        wpos_ += static_cast<long long>(len);
    }
    static size_t wr_cb(char *p, size_t s, size_t n, void *u)
    {
        auto *self = static_cast<CurlIO *>(u);
        const std::size_t total = s * n;
        if (self->ctr_on_ && self->ctr_.size > 0) // decrypted in place: curl's buffer is ours until we return
            self->ctr_apply(reinterpret_cast<unsigned char *>(p), total);
        std::size_t done = 0;
        std::unique_lock<std::mutex> lk(self->mu_);
        while (done < total)
        {
            self->cv_.wait(lk, [&] { return self->fill_ < kCap || self->abort_; });
            if (self->abort_)
                return 0; /* stops the transfer */
            const std::size_t room = kCap - self->fill_;
            const std::size_t chunk = std::min({total - done, room, kCap - self->tail_});
            std::memcpy(self->buf_.data() + self->tail_, p + done, chunk);
            self->tail_ = (self->tail_ + chunk) % kCap;
            self->fill_ += chunk;
            done += chunk;
            self->cv_.notify_all();
        }
        return total;
    }
    static int prog_cb(void *u, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
    {
        return static_cast<CurlIO *>(u)->abort_ ? 1 : 0;
    }
    void run(int64_t from)
    {
        CURL *c = curl_easy_init();
        if (c)
        {
            char range[48];
            std::snprintf(range, sizeof(range), "%lld-", static_cast<long long>(from));
            ctr_on_ = url_auth::get_ctr(url_, ctr_);
            wpos_ = from;
            std::string eff = url_;
            if (ctr_on_ && ctr_.size > 0) // v10.02: MEGA - "/start-end" suffix instead of a Range header
            {
                char sfx[64];
                std::snprintf(sfx, sizeof sfx, "/%lld-%lld", static_cast<long long>(from), ctr_.size - 1);
                eff += sfx;
                mbedtls_aes_init(&aes_);
                mbedtls_aes_setkey_enc(&aes_, ctr_.key, 128);
            }
            curl_easy_setopt(c, CURLOPT_URL, eff.c_str());
            if (!(ctr_on_ && ctr_.size > 0))
                curl_easy_setopt(c, CURLOPT_RANGE, range);
            curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
            curl_easy_setopt(c, CURLOPT_MAXREDIRS, 8L);
            curl_easy_setopt(c, CURLOPT_USERAGENT, ua_.c_str());
            curl_easy_setopt(c, CURLOPT_CAINFO, "/app0/assets/browser/res/ca-bundle.pem");
            curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
            curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
            curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
            curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
            curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, hdr_cb);
            curl_easy_setopt(c, CURLOPT_HEADERDATA, this);
            curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, wr_cb);
            curl_easy_setopt(c, CURLOPT_WRITEDATA, this);
            curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, prog_cb);
            curl_easy_setopt(c, CURLOPT_XFERINFODATA, this);
            curl_easy_setopt(c, CURLOPT_BUFFERSIZE, 256L * 1024L);
            struct curl_slist *hl = nullptr; // v10.02: auth header registered for this URL (Google Drive, Immich...)
            const std::string ah = url_auth::get(url_);
            if (!ah.empty()) hl = curl_slist_append(hl, ah.c_str());
            if (url_.find("odycdn.com") != std::string::npos) // v10.03: Odysee's CDN answers 401 without the site as referrer
            {
                hl = curl_slist_append(hl, "Referer: https://odysee.com/");
                hl = curl_slist_append(hl, "Origin: https://odysee.com");
            }
            if (hl) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
            const CURLcode r = curl_easy_perform(c);
            curl_easy_cleanup(c);
            if (hl) curl_slist_free_all(hl);
            std::lock_guard<std::mutex> lk(mu_);
            cres_ = r;
        }
        else
        {
            std::lock_guard<std::mutex> lk(mu_);
            cres_ = CURLE_FAILED_INIT;
        }
        std::lock_guard<std::mutex> lk(mu_);
        done_ = true;
        cv_.notify_all();
    }

    std::string url_, ua_;
    bool ctr_on_ = false;       // v10.02: MEGA decryption
    url_auth::Ctr ctr_{};
    mbedtls_aes_context aes_{};
    long long wpos_ = 0;
    std::vector<unsigned char> buf_;
    std::size_t head_ = 0, tail_ = 0, fill_ = 0;
    int64_t pos_ = 0, size_ = -1;
    long status_ = 0;
    CURLcode cres_ = CURLE_OK;
    bool abort_ = false, done_ = false, got_headers_ = false;
    std::mutex mu_;
    std::condition_variable cv_;
    pthread_t th_{};
    bool th_ok_ = false;
    int64_t from_ = 0;
};
} // namespace psplay
