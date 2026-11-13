# v7.19: entropia senza libSceRandom (crash.log v7.18: ogni richiesta di rete crasha subito
# dopo il breadcrumb "dns:", su ogni thread; il client DNS genera l'ID della query con
# arc4random_buf -> sceRandomGetRandomNumber, importata dalla v7.16. Stessa catena del SIGILL
# della v7.16 su stream HTTPS). Ora: sysctl(KERN_ARND) del kernel (gia' importato e sicuro),
# poi /dev/urandom. libSceRandom non e' piu' usata.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/ppcore/ppcore_shims.c')
s = io.open(p, encoding='utf-8').read()
def rep(old, new):
    global s
    assert s.count(old) == 1, (old[:60], s.count(old))
    s = s.replace(old, new)
rep('''int sceRandomGetRandomNumber(void *buf, size_t size);
void pp_log_write''', '''void pp_log_write''')
rep('''        const size_t k = n > 64 ? 64 : n; /* sceRandom: massimo 64 byte per chiamata */
        int rc = sceRandomGetRandomNumber(p, k);
        if (rc != 0 && random_kernel(p, k) != 0)''', '''        const size_t k = n > 64 ? 64 : n;
        /* v7.19: kernel (KERN_ARND) prima di tutto; sceRandomGetRandomNumber mandava in crash */
        if (random_kernel(p, k) != 0)''')
rep('''                pp_log_write("net", __func__, "nessuna fonte di entropia disponibile (sceRandom rc=%d)", rc);''',
    '''                pp_log_write("net", __func__, "nessuna fonte di entropia disponibile (KERN_ARND e /dev/urandom)");''')
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v719_a_entropy: ok')
