# v8.95 (a): HTTPS for the web panel.
#  - mbedtls: MBEDTLS_SSL_SRV_C on (the rest - ECDSA, x509 writing, pk writing, ECDHE - was already built).
#  - src/psplay/https_panel.hpp (from files/): a local CA (EC P-256, 20 years) and the panel certificate for the console's
#    IP (SAN IP, EKU serverAuth, 800 days; made again for a new IP or after 700 days, same CA); a TLS 1.2 proxy on 2125
#    passing each request to the panel on 127.0.0.1:2124 with "X-PSPlay-Peer: <client>" added after the request line.
#    Host test with the project's mbedtls: openssl verifies the chain/SAN/EKU; a verifying TLS client gets through, an
#    untrusted one is refused; injected header first; 3 MB upload and 8 MB download byte-exact; IP change keeps the CA.
#  - Panel: X-PSPlay-Peer is trusted only from 127.0.0.1 (so the PIN applies over HTTPS); GET /ca.crt (always open) gives
#    the CA to install once on the phone; session tokens now from arc4random_buf (as the TLS client).
#  - Settings > Network > Sharing & remote > "Secure web panel (HTTPS)" (row 95, ON/OFF, config/https_on.txt); started
#    at launch when on (retried every 2 s until the console has an address).
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
cfg = load('src/mbedtls/config.h')
cfg = rep(cfg, '//#define MBEDTLS_SSL_SRV_C', '#define MBEDTLS_SSL_SRV_C /* v8.95: HTTPS web panel */')
save('src/mbedtls/config.h', cfg)
shutil.copy(os.path.join(HERE, 'files', 'https_panel.hpp'), os.path.join(ROOT, 'src/psplay/https_panel.hpp'))
c = load('src/ppcore/pp_webui.c')
c = rep(c, '''    unsigned char b[16];
    int ok = 0;
    const int rfd = open("/dev/urandom", O_RDONLY);
    if (rfd >= 0) { ok = read(rfd, b, 16) == 16; close(rfd); }''', '''    unsigned char b[16];
    int ok = 0;
    extern void arc4random_buf(void *, size_t);
    arc4random_buf(b, sizeof b); /* v8.95: the same source as the TLS client */
    ok = 1;''')
c = rep(c, '''        const unsigned peer = auth_peer(fd);
        if (strcmp(path, "/login") == 0)''', '''        unsigned peer = auth_peer(fd);
        if (peer == 0x7F000001u) /* v8.95: through the HTTPS proxy - the client's address, added first by the proxy */
        {
            const char *xp = strcasestr(req, "\\nX-PSPlay-Peer:");
            if (xp)
            {
                char ipb[24] = {0};
                xp += 15;
                while (*xp == ' ') ++xp;
                for (int k = 0; k < 23 && xp[k] && xp[k] != '\\r' && xp[k] != '\\n'; ++k) ipb[k] = xp[k];
                struct in_addr ia;
                peer = inet_pton(AF_INET, ipb, &ia) == 1 ? ntohl(ia.s_addr) : 0;
            }
        }
        if (strcmp(path, "/ca.crt") == 0) /* v8.95: the console's CA, to install once on a phone */
        {
            FILE *cf = fopen(PS_PLAY_CFG "/https/ca.der", "rb");
            unsigned char der[4096];
            const size_t dn = cf ? fread(der, 1, sizeof der, cf) : 0;
            if (cf) fclose(cf);
            if (!dn) { reply(fd, "404 Not Found", "text/plain", "Turn on Settings > Network > Sharing & remote > Secure web panel (HTTPS) first.\\n"); goto cleanup; }
            char hh[320];
            snprintf(hh, sizeof hh, "HTTP/1.1 200 OK\\r\\nContent-Type: application/x-x509-ca-cert\\r\\nContent-Disposition: attachment; filename=\\"PS-Play-CA.crt\\"\\r\\n"
                     "Content-Length: %zu\\r\\nCache-Control: no-store\\r\\nConnection: close\\r\\n\\r\\n", dn);
            send_all(fd, hh, strlen(hh));
            send_all(fd, (const char *)der, dn);
            goto cleanup;
        }
        if (strcmp(path, "/login") == 0)''')
save('src/ppcore/pp_webui.c', c)
s = load('src/concepts/psplay.cpp')
s = rep(s, '#include "psplay/music_art.hpp" // v8.92', '#include "psplay/music_art.hpp" // v8.92\n#include "psplay/https_panel.hpp" // v8.95')
s = rep(s, '''            {T("Web panel PIN", "PIN del pannello web"), &tool_row_, 0, 0, kJbNames},                            // v8.94''', '''            {T("Web panel PIN", "PIN del pannello web"), &tool_row_, 0, 0, kJbNames},                            // v8.94
            {T("Secure web panel (HTTPS)", "Pannello web sicuro (HTTPS)"), &https_on_, 0, 1, kOnOff},           // v8.95''')
s = rep(s, '''        {24, 62, 54, 94, -1},               // 105 Sharing & remote (v8.94: + web panel PIN)''', '''        {24, 62, 54, 94, 95, -1},           // 105 Sharing & remote (v8.94: + web panel PIN, v8.95: + HTTPS)''')
s = rep(s, '''        Row rows[95]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores + v8.85: 4 switches + v8.94: web PIN''', '''        Row rows[96]; // v8.10..v8.72 + v8.82: high contrast + v8.84: emulator cores + v8.85: 4 switches + v8.94: web PIN + v8.95: HTTPS''')
s = rep(s, '''        rows[94] = {T("Web panel PIN", "PIN del pannello web"), ""}; // v8.94''', '''        rows[95] = {T("Secure web panel (HTTPS)", "Pannello web sicuro (HTTPS)"), ""}; // v8.95
        std::snprintf(rows[95].value, 32, "%s", kOnOff[https_on_ ? 1 : 0]);
        rows[95].toggle = https_on_ ? 1 : 0;
        rows[94] = {T("Web panel PIN", "PIN del pannello web"), ""}; // v8.94''')
s = rep(s, '''        switches_tick(feedback); // v8.85: save the switches when they change; start on the last page''', '''        switches_tick(feedback); // v8.85: save the switches when they change; start on the last page
        https_tick();            // v8.95: the HTTPS web panel''')
impl = r'''    // ================= v8.95: HTTPS web panel =================
    int https_on_ = 0, https_last_ = -1;
    double https_retry_ = 0.0;
    psplay::https::Proxy https_;
    static std::string https_ip()
    {
        const char *u = pp_webui_url();
        std::string s = u ? u : "";
        const std::size_t a = s.find("//");
        if (a == std::string::npos) return "";
        const std::size_t b = s.find_first_of(":/", a + 2);
        return s.substr(a + 2, b == std::string::npos ? std::string::npos : b - a - 2);
    }
    void https_apply(bool tell)
    {
        if (!https_on_) { https_.stop(); if (tell) store_note_ = T("Secure web panel off", "Pannello web sicuro spento"); PPL_I("https", "off"); return; }
        const std::string ip = https_ip();
        if (ip.empty() || ip == "0.0.0.0") { if (tell) store_note_ = T("Secure web panel: waiting for the network", "Pannello web sicuro: in attesa della rete"); return; }
        std::string msg;
        const bool ok = https_.start(psplay::dp("/data/ps_play/config/https"), ip, 2125, 2124, msg);
        PPL_I("https", "start on %s: %s (%s)", ip.c_str(), ok ? "ok" : "failed", msg.c_str());
        if (tell)
            store_note_ = ok ? std::string(T("Secure panel: https://", "Pannello sicuro: https://")) + ip + ":2125  \xC2\xB7  " +
                                   T("on the phone, install once http://", "sul telefono installa una volta http://") + ip + ":2124/ca.crt"
                             : std::string(T("Secure web panel failed: ", "Pannello web sicuro non avviato: ")) + msg;
    }
    void https_tick()
    {
        if (https_last_ < 0) // first frame: the saved choice
        {
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/https_on.txt"), "rb")) { int v = 0; if (std::fscanf(f, "%d", &v) == 1) https_on_ = v ? 1 : 0; std::fclose(f); }
            https_last_ = https_on_;
            if (https_on_) https_apply(false);
            return;
        }
        if (https_on_ != https_last_)
        {
            https_last_ = https_on_;
            ::mkdir(psplay::dp("/data/ps_play/config"), 0777);
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/config/https_on.txt"), "wb")) { std::fprintf(f, "%d\n", https_on_); std::fclose(f); }
            https_apply(true);
        }
        else if (https_on_ && !https_.running() && clock_ - https_retry_ > 2.0) // the network was not ready at launch
        {
            https_retry_ = clock_;
            https_apply(false);
        }
    }
'''
s = rep(s, '    // ================= v8.92: Stremio next episode =================', impl + '    // ================= v8.92: Stremio next episode =================')
save('src/concepts/psplay.cpp', s)
print('patch_v895_a_https: ok')
