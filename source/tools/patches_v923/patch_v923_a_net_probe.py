# v9.23 (a): browser stays on a white page with the DuckDuckGo address (user, v9.22) and NetSurf logs no error - the
#  fetch never ends. Checked in code: the main loop still runs schedule_run() at least every 100 ms (our input wait is
#  correct), curl resolves with getaddrinfo (threaded resolver = PS Play's resolver), Choices has ca_bundle.
#  So test the network itself, with the same libcurl NetSurf uses, before NetSurf starts ("probe 6"): curl version, then
#  a GET of the homepage with the same CA list - curl result + message, HTTP code, bytes, DNS/connect/TLS/total times;
#  on failure the same GET without certificate checks, to tell certificates from network.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/ns_probe.hpp')
h = rep(h, '#include <zlib.h>\n', '#include <zlib.h>\n#include <curl/curl.h>\n')
h = rep(h, '''} // namespace psplay''', '''// v9.23: the network as NetSurf sees it - same libcurl, same CA list
inline void ns_probe_net_once(const char *url, const char *ca, bool verify)
{
    CURL *c = curl_easy_init();
    if (!c)
    {
        PPL_I("browser", "probe 6 FAIL: curl_easy_init");
        return;
    }
    std::size_t got = 0;
    char err[CURL_ERROR_SIZE] = {0};
    curl_easy_setopt(c, CURLOPT_URL, url);
    if (ca && *ca)
        curl_easy_setopt(c, CURLOPT_CAINFO, ca);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, verify ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, verify ? 2L : 0L);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "NetSurf/3.11 (PS Play probe)");
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, err);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, +[](char *, std::size_t s, std::size_t n, void *u) -> std::size_t {
        *static_cast<std::size_t *>(u) += s * n;
        return s * n;
    });
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &got);
    const CURLcode rc = curl_easy_perform(c);
    long code = 0;
    double tn = 0, tc = 0, ta = 0, tt = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_getinfo(c, CURLINFO_NAMELOOKUP_TIME, &tn);
    curl_easy_getinfo(c, CURLINFO_CONNECT_TIME, &tc);
    curl_easy_getinfo(c, CURLINFO_APPCONNECT_TIME, &ta);
    curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &tt);
    PPL_I("browser", "probe 6 %s GET %s -> curl %d %s [%s], HTTP %ld, %zu B, dns %.2f s, connect %.2f s, tls %.2f s, total %.2f s",
          verify ? "verified" : "UNVERIFIED", url, static_cast<int>(rc), curl_easy_strerror(rc), err, code, got, tn, tc, ta, tt);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK && verify) // certificates or network?
        ns_probe_net_once(url, ca, false);
}
inline void ns_probe_net(const char *url, const char *ca)
{
    PPL_I("browser", "probe 6 %s", curl_version());
    ns_probe_net_once(url, ca, true);
}
} // namespace psplay''')
save('src/psplay/ns_probe.hpp', h)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''        ns_write_config(); // v9.19 (replaces the v9.13 asset copy)''', '''        ns_write_config(); // v9.19 (replaces the v9.13 asset copy)
        psplay::ns_probe_net("https://html.duckduckgo.com/html/", ::access(psplay::dp("/data/ps_play/certs/cacert.pem"), R_OK) == 0
                                                                     ? psplay::dp("/data/ps_play/certs/cacert.pem")
                                                                     : "/app0/assets/browser/res/ca-bundle.pem"); // v9.23''')
save('src/concepts/psplay.cpp', p)
print('patch_v923_a_net_probe: ok')
