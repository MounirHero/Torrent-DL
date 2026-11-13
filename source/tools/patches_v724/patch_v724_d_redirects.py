# v7.24: redirect HTTP seguiti (Stremio senza catalogo Cinemeta, copertine mancanti).
# Dai log: GET https://v3-cinemeta.strem.io/catalog/movie/top.json -> HTTP 307 (96 B):
# Cinemeta reindirizza i cataloghi su un altro server; l'app non seguiva i redirect (per
# https:// perdeva perfino la destinazione) e trattava i 96 byte del redirect come errore.
# Stessa causa per le copertine con 301. L'ELF li segue.
#  - http_get segue fino a 5 redirect (301/302/303/307/308), http e https; Location assoluto,
#    relativo alla radice ("/x") o senza schema ("//host/x"); final_url = indirizzo finale
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

n = load('src/psplay/net.hpp')
n = rep(n, '''inline thread_local char g_net_err[160] = "";''',
        '''inline thread_local char g_net_err[160] = "";
// v7.24: destinazione dell'ultimo redirect (header Location), http e https
// (buffer char: thread_local con distruttore richiede __cxa_thread_atexit_impl, assente su PS5)
inline thread_local char g_http_location[1536] = "";
inline void http_note_location(const std::string &headers)
{
    g_http_location[0] = 0;
    std::size_t p = 0;
    while ((p = headers.find('\\n', p)) != std::string::npos)
    {
        ++p;
        if (headers.size() - p > 9 && (headers.compare(p, 9, "Location:") == 0 ||
                                        headers.compare(p, 9, "location:") == 0))
        {
            const std::size_t b = headers.find_first_not_of(" \\t", p + 9);
            const std::size_t e = headers.find_first_of("\\r\\n", b);
            if (b != std::string::npos)
            {
                const std::string v = headers.substr(b, e == std::string::npos ? std::string::npos : e - b);
                std::snprintf(g_http_location, sizeof(g_http_location), "%s", v.c_str());
            }
            return;
        }
    }
}''')
n = rep(n, '''    std::string headers = raw.substr(0, hdr_end);
    body = raw.substr(hdr_end + 4);

    // redirect semplici (301/302/307/308) verso http://''', '''    std::string headers = raw.substr(0, hdr_end);
    body = raw.substr(hdr_end + 4);
    http_note_location(headers); // v7.24

    // redirect semplici (301/302/307/308) verso http://''')
n = rep(n, '''    g_net_err[0] = 0;
    const std::uint64_t t0 = ::psplay::log::now_ms();
    ::psplay::log::set_ctx(::psplay::log::Ctx::net, "GET " + redact_url(url));
    const int st = http_get_impl(url, body, max_bytes, final_url);
    net_log("GET", url, st, body.size(), ::psplay::log::now_ms() - t0, &body);
    return st;''', '''    // v7.24: segue fino a 5 redirect (prima un 301/307 era trattato come errore)
    std::string cur = url;
    int st = -1;
    for (int hop = 0; hop <= 5; ++hop)
    {
        g_net_err[0] = 0;
        g_http_location[0] = 0;
        const std::uint64_t t0 = ::psplay::log::now_ms();
        ::psplay::log::set_ctx(::psplay::log::Ctx::net, "GET " + redact_url(cur));
        st = http_get_impl(cur, body, max_bytes, nullptr);
        net_log("GET", cur, st, body.size(), ::psplay::log::now_ms() - t0, &body);
        const bool redirect = st == 301 || st == 302 || st == 303 || st == 307 || st == 308;
        if (!redirect || !g_http_location[0] || hop == 5)
            break;
        std::string next = g_http_location;
        if (next.rfind("//", 0) == 0)
            next = (cur.rfind("https:", 0) == 0 ? "https:" : "http:") + next;
        else if (next[0] == '/')
        {
            const std::size_t s = cur.find("://");
            const std::size_t e = s == std::string::npos ? std::string::npos : cur.find('/', s + 3);
            next = (e == std::string::npos ? cur : cur.substr(0, e)) + next;
        }
        else if (next.rfind("http://", 0) != 0 && next.rfind("https://", 0) != 0)
        {
            const std::size_t e = cur.rfind('/');
            next = cur.substr(0, e + 1) + next;
        }
        PPL_D("net", "redirect %d -> %s", st, redact_url(next).c_str());
        cur = next;
    }
    if (final_url)
        *final_url = cur;
    return st;''')
save('src/psplay/net.hpp', n)

t = load('src/psplay/tls.hpp')
t = rep(t, '''    const std::string headers = body.substr(0, hdr_end);''',
        '''    const std::string headers = body.substr(0, hdr_end);
    http_note_location(headers); // v7.24: per i redirect''')
save('src/psplay/tls.hpp', t)
print('patch_v724_d_redirects: ok')
