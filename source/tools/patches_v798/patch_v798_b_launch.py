# v7.98 (b): avvio giochi - parametri corretti (0x80940005 = argv/params nulli)
# sceSystemServiceLaunchApp e sceLncUtilLaunchApp falliscono con 0x80940005 se argv e' NULL.
# Si passa un argv valido (array con terminatore NULL). Si prova prima LncUtil (se risolto),
# poi SystemService con argv valido; log del modulo e del codice per diagnosi.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        int rc = -1;
        const char *via = "nessuno";
        if (lnc) { rc = lnc(tid.c_str(), nullptr, &p); via = "LncUtil"; }
        if (rc < 0)
        {
            // ripiego 1: SystemService
            const int32_t hs = sceKernelLoadStartModule("/system/common/lib/libSceSystemService.sprx", 0, nullptr, 0, nullptr, nullptr);
            int (*ssl)(const char *, const char **, void *) = nullptr;
            if (hs >= 0)
                sceKernelDlsym(hs, "sceSystemServiceLaunchApp", reinterpret_cast<void **>(&ssl));
            if (ssl) { rc = ssl(tid.c_str(), nullptr, nullptr); via = "SystemService"; }
        }''',
        '''        int rc = -1;
        const char *via = "nessuno";
        // v7.98: argv valido (terminatore NULL): con argv=NULL le funzioni tornano 0x80940005
        const char *argv[2] = {tid.c_str(), nullptr};
        bool lnc_ok = (hl >= 0 && lnc != nullptr);
        if (lnc) { rc = lnc(tid.c_str(), argv, &p); via = "LncUtil"; }
        PPL_I("gametools", "LncUtil modulo=%d sym=%d", static_cast<int>(hl), lnc ? 1 : 0);
        if (rc < 0)
        {
            // ripiego 1: SystemService con argv valido
            const int32_t hs = sceKernelLoadStartModule("/system/common/lib/libSceSystemService.sprx", 0, nullptr, 0, nullptr, nullptr);
            int (*ssl)(const char *, const char **, void *) = nullptr;
            if (hs >= 0)
                sceKernelDlsym(hs, "sceSystemServiceLaunchApp", reinterpret_cast<void **>(&ssl));
            if (ssl) { rc = ssl(tid.c_str(), argv, nullptr); via = "SystemService"; }
        }
        (void)lnc_ok;''')
save('src/concepts/psplay.cpp', s)
print('patch_v798_b_launch: ok')
