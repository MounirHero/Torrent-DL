# v7.24: HTTPS in parallelo (WebUI che "impalla", copertine dello shop lentissime).
# Il lock TLS globale (v6.2) era tenuto per TUTTA la sessione (handshake + intero corpo):
# un trasferimento lento fermava ogni altra richiesta HTTPS dell'app (copertine, cataloghi,
# Stremio, richieste fatte dal WebUI tramite la console).
# Ogni sessione nativa ha gia' contesto, config e DRBG propri; l'ELF fa gia' girare sessioni
# TLS concorrenti (pp_tls.c v101.111) serializzando solo il DRBG condiviso. Lo stato globale
# di mbedtls 2.28 si limita a tabelle inizializzate alla prima volta (AES non-ROM, elenco
# cipher suite, curve ellittiche, cifrari, digest): pre-inizializzate all'avvio, prima di
# qualsiasi thread di rete (curve trovate con ThreadSanitizer nel test su PC).
#  - tls.hpp: fino a 4 sessioni contemporanee (semaforo) invece di 1; tls_prime() all'avvio
#  - uscita di sicurezza: /data/ps_play/tls_serial.txt -> una sessione alla volta come prima
#  - pp_resolver.c: DRBG condiviso protetto da mutex (come pp_tls.c), init una volta sola
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

t = load('src/psplay/tls.hpp')
t = rep(t, '''#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ssl.h>''', '''#include <mbedtls/aes.h>
#include <mbedtls/cipher.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecp.h>
#include <mbedtls/md.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ciphersuites.h>''')
t = rep(t, '''// HTTPS GET. Ritorna lo status HTTP o -1 su errore TLS/rete.''',
        '''// v7.24: tabelle globali di mbedtls inizializzate alla prima volta (AES non-ROM, elenco
// cipher suite): si preparano qui, all'avvio, prima di qualsiasi thread di rete.
inline void tls_prime()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    unsigned char key[32] = {0}, in[16] = {0}, out[16];
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_enc(&aes, key, 256);
    mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, in, out);
    mbedtls_aes_setkey_dec(&aes, key, 256);
    mbedtls_aes_free(&aes);
    (void)mbedtls_ssl_list_ciphersuites();
    (void)mbedtls_ecp_grp_id_list(); // trovata con ThreadSanitizer (ClientHello)
    (void)mbedtls_ecp_curve_list();
    (void)mbedtls_cipher_list();
    (void)mbedtls_md_list();
}

namespace tls_detail
{
// v7.24: sessioni HTTPS contemporanee (prima 1 sola per tutto il processo)
struct TlsGate
{
    pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
    int active = 0;
    int limit = -1;
    int max_now()
    {
        if (limit < 0)
        {
            struct stat st {};
            limit = ::stat(::psplay::dp("/data/ps_play/tls_serial.txt"), &st) == 0 ? 1 : 4;
            PPL_I("tls", "sessioni HTTPS contemporanee: %d%s", limit,
                  limit == 1 ? " (tls_serial.txt presente)" : "");
        }
        return limit;
    }
};
inline TlsGate &tls_gate()
{
    static TlsGate g;
    return g;
}
} // namespace tls_detail

// HTTPS GET. Ritorna lo status HTTP o -1 su errore TLS/rete.''')
t = rep(t, '''    static pthread_mutex_t kTlsMu = PTHREAD_MUTEX_INITIALIZER;
    // v7.18: DNS e connessione FUORI dal lock (prima una rete lenta bloccava ogni HTTPS)
    int fd = tcp_connect(u.host, u.port, 8);
    if (fd < 0)
        return -1;
    const std::uint64_t tw = ::psplay::log::now_ms();
    ::pthread_mutex_lock(&kTlsMu);
    if (::psplay::log::now_ms() - tw > 500)
        PPL_W("tls", "attesa lock TLS %llu ms per %s (un'altra sessione HTTPS lo tiene: "
                     "vedi download lunghi)",
              static_cast<unsigned long long>(::psplay::log::now_ms() - tw), u.host.c_str());
    struct TlsUnlock
    {
        pthread_mutex_t *m;
        ~TlsUnlock() { ::pthread_mutex_unlock(m); }
    } unlock_{&kTlsMu};''', '''    // v7.24: non piu' un lock unico ma un limite di sessioni contemporanee (vedi TlsGate)
    tls_prime();
    // v7.18: DNS e connessione FUORI dal lock (prima una rete lenta bloccava ogni HTTPS)
    int fd = tcp_connect(u.host, u.port, 8);
    if (fd < 0)
        return -1;
    const std::uint64_t tw = ::psplay::log::now_ms();
    tls_detail::TlsGate &gate = tls_detail::tls_gate();
    ::pthread_mutex_lock(&gate.mu);
    while (gate.active >= gate.max_now())
        ::pthread_cond_wait(&gate.cv, &gate.mu);
    ++gate.active;
    ::pthread_mutex_unlock(&gate.mu);
    if (::psplay::log::now_ms() - tw > 500)
        PPL_W("tls", "attesa %llu ms per una sessione HTTPS libera (%s)",
              static_cast<unsigned long long>(::psplay::log::now_ms() - tw), u.host.c_str());
    struct TlsRelease
    {
        tls_detail::TlsGate *g;
        ~TlsRelease()
        {
            ::pthread_mutex_lock(&g->mu);
            --g->active;
            ::pthread_cond_signal(&g->cv);
            ::pthread_mutex_unlock(&g->mu);
        }
    } release_{&gate};''')
if '#include <sys/stat.h>' not in t:
    t = rep(t, '#include <cstdlib>', '#include <cstdlib>\n#include <sys/stat.h>')
save('src/psplay/tls.hpp', t)

# prime all'avvio, prima che partano i thread di rete
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        psplay::log::init("PS Play Native GL v7.23");''',
        '''        psplay::log::init("PS Play Native GL v7.24");
        psplay::tls_prime(); // v7.24: tabelle mbedtls pronte prima delle sessioni in parallelo''')
s = rep(s, '"PS Play Native GL v7.23 avviato, root="', '"PS Play Native GL v7.24 avviato, root="')
save('src/concepts/psplay.cpp', s)

# pp_resolver.c: DRBG condiviso -> callback serializzato, init protetto
r = load('src/ppcore/pp_resolver.c')
r = rep(r, '''static int tls_init_once(void) {
    if (tls_global_done) return 0;''', '''#ifndef PP_USE_OPENSSL
/* v7.24: DRBG condiviso da tutte le sessioni -> serializzato (come pp_tls.c v101.111) */
static pthread_mutex_t s_rng_mtx = PTHREAD_MUTEX_INITIALIZER;
static int rng_locked(void *ctx, unsigned char *buf, size_t len)
{
    (void)ctx;
    pthread_mutex_lock(&s_rng_mtx);
    int rc = mbedtls_ctr_drbg_random(&s_drbg, buf, len);
    pthread_mutex_unlock(&s_rng_mtx);
    return rc;
}
#endif
static pthread_mutex_t s_init_mtx = PTHREAD_MUTEX_INITIALIZER;
static int tls_init_once_locked(void);
static int tls_init_once(void) {
    pthread_mutex_lock(&s_init_mtx); /* v7.24: init una volta sola anche da thread diversi */
    int rc = tls_init_once_locked();
    pthread_mutex_unlock(&s_init_mtx);
    return rc;
}
static int tls_init_once_locked(void) {
    if (tls_global_done) return 0;''')
r = rep(r, '''    mbedtls_ssl_conf_rng(&s_conf, mbedtls_ctr_drbg_random, &s_drbg);''',
        '''    mbedtls_ssl_conf_rng(&s_conf, rng_locked, NULL);''')
if '#include <pthread.h>' not in r:
    r = r.replace('#include <string.h>', '#include <string.h>\n#include <pthread.h>', 1)
save('src/ppcore/pp_resolver.c', r)
print('patch_v724_c_tls: ok')
