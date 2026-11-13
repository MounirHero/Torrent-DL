# v8.04 (b): servizio ppdl incorporato nell'eseguibile + niente loop di sostituzione
# Dai log: sulla console girava l'app v8.03 ma /app0/assets/payloads/ppdl.elf era ancora il v1
# (655776 byte, la copia del pacchetto non aveva aggiornato quel file). Il client chiudeva il v1
# e rilanciava lo stesso file, ogni secondo, all'infinito.
#  - ppdl.elf v2 e' ora un array dentro l'app (src/ppcore/ppdl_blob.c): versione sempre allineata
#  - si prova a sostituire un servizio vecchio al massimo 2 volte per sessione; poi i download
#    restano all'app (con un avviso nel log) invece di andare in loop
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

elf = open(os.path.join(HERE, 'files', 'ppdl.elf'), 'rb').read()
lines = []
for i in range(0, len(elf), 64):
    lines.append(','.join(str(b) for b in elf[i:i + 64]))
blob = ('/* GENERATO da tools/patches_v804/patch_v804_b_ppdl_embed.py: ppdl.elf v2 incorporato */\n'
        'const unsigned char g_ppdl_elf[] = {\n' + ',\n'.join(lines) + '\n};\n'
        'const unsigned long g_ppdl_elf_len = %dUL;\n' % len(elf))
io.open(os.path.join(ROOT, 'src/ppcore/ppdl_blob.c'), 'w', encoding='utf-8').write(blob)

d = load('src/psplay/download.hpp')
d = rep(d, '''    void launch()
    {
        launched_ = ::time(nullptr);
        FILE *f = std::fopen("/app0/assets/payloads/ppdl.elf", "rb");
        if (!f)
        {
            PPL_W("bgdl", "ppdl.elf non trovato nel pacchetto");
            return;
        }
        std::vector<char> elf;
        char b[65536];
        std::size_t r;
        while ((r = std::fread(b, 1, sizeof(b), f)) > 0)
            elf.insert(elf.end(), b, b + r);
        std::fclose(f);''', '''    void launch()
    {
        launched_ = ::time(nullptr);
        // v8.04: il servizio e' incorporato nell'app (stessa versione, niente file vecchi nel pacchetto)
        std::vector<char> elf(reinterpret_cast<const char *>(g_ppdl_elf),
                              reinterpret_cast<const char *>(g_ppdl_elf) + g_ppdl_elf_len);''')
d = rep(d, '''                // v8.02: un servizio v1 non sa risolvere gli host: chiudilo, riparte il v2
                if (alive_ && out.rfind("PONG ppdl 2", 0) != 0)
                {
                    std::string q;
                    ask("QUIT", q);
                    PPL_I("bgdl", "servizio vecchio (%s): chiuso, avvio la versione nuova", out.c_str());
                    alive_ = false;
                    launched_ = 0;
                }''', '''                // v8.02/v8.04: un servizio v1 non sa risolvere gli host: sostituiscilo, ma al
                // massimo 2 volte per sessione (prima andava in loop ogni secondo)
                if (alive_ && out.rfind("PONG ppdl 2", 0) != 0)
                {
                    if (replace_tries_ < 2)
                    {
                        ++replace_tries_;
                        std::string q;
                        ask("QUIT", q);
                        PPL_I("bgdl", "servizio vecchio (%s): chiuso, avvio la versione incorporata (%d/2)",
                              out.c_str(), replace_tries_);
                        alive_ = false;
                        launched_ = 0;
                    }
                    else
                    {
                        if (!old_warned_)
                            PPL_W("bgdl", "servizio vecchio ancora attivo: i download restano all'app");
                        old_warned_ = true;
                        alive_ = false;
                        old_stuck_ = true;
                    }
                }''')
d = rep(d, '''    bool started_ = false, loaded_ = false, enabled_ = true, alive_ = false;''',
        '''    bool started_ = false, loaded_ = false, enabled_ = true, alive_ = false;
    int replace_tries_ = 0;                  // v8.04
    bool old_warned_ = false, old_stuck_ = false;''')
# con un servizio vecchio bloccato non rilanciare in continuazione
d = rep(d, '''            if (!alive_ && !pend.empty() && ::time(nullptr) - launched_ > 15)
                launch();''', '''            if (!alive_ && !old_stuck_ && !pend.empty() && ::time(nullptr) - launched_ > 15)
                launch();''')
# dichiarazioni del blob a livello di file (extern "C" non e' ammesso dentro una funzione)
first_ns = d.find('namespace psplay')
assert first_ns > 0
d = d[:first_ns] + 'extern "C" {\nextern const unsigned char g_ppdl_elf[];\nextern const unsigned long g_ppdl_elf_len;\n}\n' + d[first_ns:]
save('src/psplay/download.hpp', d)
print('patch_v804_b_ppdl_embed: ok (%d byte incorporati)' % len(elf))
