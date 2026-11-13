# v7.29: Payload Hub - barra di avanzamento durante il download dei payload
# http_get leggeva tutto in memoria senza avanzamento. Ora:
#  - net.hpp: HttpProgress (byte ricevuti + totale da Content-Length), attivato per thread
#    solo da chi lo chiede (g_http_prog); aggiornato nei cicli HTTP e HTTPS, intestazione
#    cercata una volta sola (costo lineare anche su file grandi)
#  - payload_hub: lo attiva per i download e espone file/byte/totale
#  - pagina Payload Hub: barra con nome, percentuale e MB
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

n = load('src/psplay/net.hpp')
n = rep(n, '''inline thread_local char g_net_err[160] = "";''', '''inline thread_local char g_net_err[160] = "";
// v7.29: avanzamento di un download (attivato per thread da chi lo chiede)
struct HttpProgress
{
    std::atomic<long long> done{0}, total{0};
    long long hdr = -1; // fine intestazione nel buffer grezzo (solo il thread che scarica)
};
inline thread_local HttpProgress *g_http_prog = nullptr;
inline void http_prog_begin()
{
    if (g_http_prog)
    {
        g_http_prog->hdr = -1;
        g_http_prog->done = 0;
        g_http_prog->total = 0;
    }
}
inline void http_prog_note(const std::string &raw)
{
    HttpProgress *p = g_http_prog;
    if (!p)
        return;
    if (p->hdr < 0 && raw.size() < (256u << 10))
    {
        const std::size_t he = raw.find("\\r\\n\\r\\n");
        if (he != std::string::npos)
        {
            p->hdr = static_cast<long long>(he) + 4;
            for (const char *k : {"Content-Length:", "content-length:", "Content-length:"})
            {
                const std::size_t c = raw.find(k);
                if (c != std::string::npos && c < he)
                {
                    p->total = std::atoll(raw.c_str() + c + 15);
                    break;
                }
            }
        }
    }
    if (p->hdr >= 0)
        p->done = static_cast<long long>(raw.size()) - p->hdr;
}''')
if '#include <atomic>' not in n:
    n = n.replace('#include <cerrno>', '#include <atomic>\n#include <cerrno>\n#include <cstdlib>', 1)
n = rep(n, '''    std::string raw;
    char buf[8192];
    while (static_cast<int>(raw.size()) < max_bytes)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        raw.append(buf, static_cast<std::size_t>(n));
    }
    ::close(fd);
    int status = -1;''', '''    std::string raw;
    char buf[8192];
    http_prog_begin(); // v7.29
    while (static_cast<int>(raw.size()) < max_bytes)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        raw.append(buf, static_cast<std::size_t>(n));
        http_prog_note(raw);
    }
    ::close(fd);
    int status = -1;''', 2)
save('src/psplay/net.hpp', n)

t = load('src/psplay/tls.hpp')
t = rep(t, '''        unsigned char buf[16384];
        while (static_cast<int>(body.size()) < max_bytes)
        {
            rc = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
            if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE)
                continue;
            if (rc <= 0)
                break;
            body.append(reinterpret_cast<char *>(buf), static_cast<std::size_t>(rc));
        }''', '''        unsigned char buf[16384];
        http_prog_begin(); // v7.29
        while (static_cast<int>(body.size()) < max_bytes)
        {
            rc = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
            if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE)
                continue;
            if (rc <= 0)
                break;
            body.append(reinterpret_cast<char *>(buf), static_cast<std::size_t>(rc));
            http_prog_note(body);
        }''')
save('src/psplay/tls.hpp', t)

h = load('src/psplay/payload_hub.hpp')
h = rep(h, '''            case Job::download:
            {
                std::string body;
                const int st = http_get(j.a, body, 64 << 20);''', '''            case Job::download:
            {
                std::string body;
                ::pthread_mutex_lock(&mx_);
                prog_file_ = j.name.empty() ? j.file : j.name; // v7.29: avanzamento
                ::pthread_mutex_unlock(&mx_);
                prog_.done = 0;
                prog_.total = 0;
                prog_on_ = true;
                g_http_prog = &prog_;
                const int st = http_get(j.a, body, 64 << 20);
                g_http_prog = nullptr;
                prog_on_ = false;''')
h = rep(h, '''    pthread_mutex_t mx_;''', '''    pthread_mutex_t mx_;
    // v7.29: avanzamento del download in corso
    HttpProgress prog_;
    std::atomic<bool> prog_on_{false};
    std::string prog_file_;

  public:
    bool download_progress(std::string &file, long long &done, long long &total)
    {
        if (!prog_on_.load())
            return false;
        ::pthread_mutex_lock(&mx_);
        file = prog_file_;
        ::pthread_mutex_unlock(&mx_);
        done = prog_.done.load();
        total = prog_.total.load();
        return true;
    }

  private:''')
if '#include <atomic>' not in h:
    h = h.replace('#include <algorithm>', '#include <algorithm>\n#include <atomic>', 1)
save('src/psplay/payload_hub.hpp', h)

s = load('src/concepts/psplay.cpp')
s = rep(s, '''        ui::text(list, fonts.regular, line.c_str(), 48, 232, 18, kWhite.with_alpha(0.5f));
    }''', '''        ui::text(list, fonts.regular, line.c_str(), 48, 232, 18, kWhite.with_alpha(0.5f));
        // v7.29: barra di avanzamento del download in corso
        std::string pf;
        long long pd = 0, pt = 0;
        if (const_cast<psplay::PayloadHub &>(ph_).download_progress(pf, pd, pt))
        {
            const Rect box{1180, 196, 692, 54};
            list.rounded_rect(box, 12, Color::rgb(0x0d1220, 0.92f));
            list.bordered_rect(box, 12, Color::rgb(0x000000, 0.0f), 1.5f, page_accent_.with_alpha(0.5f));
            const float fr = pt > 0 ? tween::clamp01(static_cast<float>(pd) / static_cast<float>(pt)) : 0.0f;
            const Rect bar{box.x + 16, box.y + 36, box.w - 32, 8};
            list.rounded_rect(bar, 4, kWhite.with_alpha(0.12f));
            if (pt > 0)
                list.rounded_rect({bar.x, bar.y, bar.w * fr, bar.h}, 4, page_accent_);
            else // totale sconosciuto: barra che scorre
            {
                const float ph = static_cast<float>(std::fmod(clock_ * 0.6, 1.0));
                list.rounded_rect({bar.x + (bar.w - 120) * ph, bar.y, 120, bar.h}, 4, page_accent_);
            }
            char t[160];
            if (pt > 0)
                std::snprintf(t, sizeof(t), "%s  %.0f%%  \\xC2\\xB7  %.1f / %.1f MB", pf.substr(0, 40).c_str(), fr * 100.0f,
                              pd / 1048576.0, pt / 1048576.0);
            else
                std::snprintf(t, sizeof(t), "%s  \\xC2\\xB7  %.1f MB", pf.substr(0, 40).c_str(), pd / 1048576.0);
            ui::text(list, fonts.semibold, t, box.x + 16, box.y + 26, 17, kWhite);
        }
    }''')
save('src/concepts/psplay.cpp', s)
print('patch_v729_b_payload_progress: ok')
