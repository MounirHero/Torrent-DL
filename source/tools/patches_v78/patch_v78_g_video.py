# v7.8: log del player video (apertura, codec, errori ffmpeg con testo)
import io
p='/mnt/agents/work/bbr/ps5-homebrew-ui/src/psplay/video.hpp'
s=io.open(p,encoding='utf-8').read()
def rep(old,new):
    global s
    assert s.count(old)==1,(old[:60],s.count(old)); s=s.replace(old,new)
rep('''#include "audio/stream_ring.hpp"

#include <atomic>''','''#include "audio/stream_ring.hpp"
#include "psplay/net.hpp"  // redact_url
#include "psplay/plog.hpp"

#include <atomic>''')
rep('''    bool open(const std::string &url)
    {
        close();
        url_ = url;
        stop_ = false;
        error_.clear();
        if (pthread_create(&th_, nullptr, &VideoPlayer::thread_main, this) != 0)
        {
            error_ = "thread non creato";
            return false;
        }
        // attendi l'apertura (max 12 s)
        for (int i = 0; i < 1200 && !opened_ && error_.empty(); ++i)
            usleep(10000);
        if (!opened_)
        {
            close();
            if (error_.empty())
                error_ = "timeout apertura stream";
            return false;
        }
        return true;
    }''','''    bool open(const std::string &url)
    {
        close();
        url_ = url;
        stop_ = false;
        error_.clear();
        const std::uint64_t t0 = ::psplay::log::now_ms();
        const std::string shown = ::psplay::redact_url(url);
        ::psplay::log::set_ctx(::psplay::log::Ctx::media, shown);
        PPL_I("video", "apertura %s", shown.c_str());
        if (pthread_create(&th_, nullptr, &VideoPlayer::thread_main, this) != 0)
        {
            error_ = "thread non creato";
            PPL_E("video", "pthread_create fallito per il decoder");
            return false;
        }
        // attendi l'apertura (max 12 s). NB: gira sul main thread -> la UI e'
        // ferma per tutta l'attesa (il watchdog lo segnala nel log).
        for (int i = 0; i < 1200 && !opened_ && error_.empty(); ++i)
            usleep(10000);
        const unsigned long long ms =
            static_cast<unsigned long long>(::psplay::log::now_ms() - t0);
        if (!opened_)
        {
            close();
            if (error_.empty())
                error_ = "timeout apertura stream";
            PPL_E("video", "apertura FALLITA dopo %llu ms: %s | %s", ms, error_.c_str(),
                  shown.c_str());
            return false;
        }
        PPL_I("video", "aperto in %llu ms: video=%s audio=%s durata=%.1f s %dx%d", ms,
              codec_v_.c_str(), codec_a_.c_str(), dur_, vw_log_, vh_log_);
        if (ms > 1500)
            PPL_W("video", "apertura lenta (%llu ms) bloccante sul main thread", ms);
        return true;
    }'''),
rep('''        if (avformat_open_input(&fmt, url_.c_str(), nullptr, &opts) < 0)
        {
            error_ = "stream non apribile";''','''        const int orc = avformat_open_input(&fmt, url_.c_str(), nullptr, &opts);
        if (orc < 0)
        {
            char eb[128] = {};
            av_strerror(orc, eb, sizeof(eb));
            error_ = std::string("stream non apribile: ") + eb;''')
rep('''        if (avformat_find_stream_info(fmt, nullptr) < 0)
        {
            error_ = "info stream assenti";''','''        const int src = avformat_find_stream_info(fmt, nullptr);
        if (src < 0)
        {
            char eb[128] = {};
            av_strerror(src, eb, sizeof(eb));
            error_ = std::string("info stream assenti: ") + eb;''')
rep('''                vdec->thread_count = 4;
                if (avcodec_open2(vdec, c, nullptr) < 0)
                {
                    avcodec_free_context(&vdec);
                }''','''                vdec->thread_count = 4;
                if (avcodec_open2(vdec, c, nullptr) < 0)
                {
                    PPL_W("video", "decoder video %s non apribile", c->name);
                    avcodec_free_context(&vdec);
                }''')
rep('''                if (avcodec_open2(adec, c, nullptr) < 0)
                {
                    avcodec_free_context(&adec);
                }''','''                if (avcodec_open2(adec, c, nullptr) < 0)
                {
                    PPL_W("video", "decoder audio %s non apribile", c->name);
                    avcodec_free_context(&adec);
                }''')
rep('''        if (!vdec && !adec)
        {
            error_ = "nessuna traccia decodificabile";''','''        if (vs >= 0 && !vdec)
            PPL_W("video", "traccia video presente ma decoder assente (codec id %d)",
                  static_cast<int>(fmt->streams[vs]->codecpar->codec_id));
        if (as >= 0 && !adec)
            PPL_W("video", "traccia audio presente ma decoder assente (codec id %d)",
                  static_cast<int>(fmt->streams[as]->codecpar->codec_id));
        if (!vdec && !adec)
        {
            error_ = "nessuna traccia decodificabile";''')
rep('''                swr_init(swr) < 0)
            {
                swr_free(&swr);
            }''','''                swr_init(swr) < 0)
            {
                PPL_W("video", "resampler audio non inizializzato: video senza audio");
                swr_free(&swr);
            }''')
rep('''        if (fmt->duration > 0)
            dur_ = static_cast<double>(fmt->duration) / AV_TIME_BASE;
        opened_ = true;''','''        if (fmt->duration > 0)
            dur_ = static_cast<double>(fmt->duration) / AV_TIME_BASE;
        if (vdec)
        {
            vw_log_ = vdec->width;
            vh_log_ = vdec->height;
        }
        opened_ = true;''')
# membri
i=s.rindex('  private:')
s=s[:i]+'''  private:
    int vw_log_ = 0, vh_log_ = 0; // v7.8: solo per il log
'''+s[i+len('  private:\n'):]
io.open(p,'w',encoding='utf-8').write(s); print('ok video.hpp')
