# v7.96 (b): i giochi non si avviavano (rc=0x80940005)
# sceLncUtilLaunchApp sta in libSceLncUtil.sprx, non in libSceSystemService.sprx: il dlsym
# falliva, l'app ripiegava su sceSystemServiceLaunchApp che ritorna 0x80940005. Ora carica
# il modulo giusto e usa LncUtil, con piu' ripieghi (anche ShellCore via LaunchByUri).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        const int32_t h = sceKernelLoadStartModule("/system/common/lib/libSceSystemService.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (h < 0)
        {
            PPL_W("gametools", "libSceSystemService non caricato (0x%08x)", static_cast<unsigned>(h));
            return false;
        }
        struct LncParam
        {
            std::uint32_t size;
            std::int32_t user_id;
            std::uint32_t app_opt;
            std::uint64_t crash_report;
            std::uint32_t check_flag;
        } p{sizeof(LncParam), -1, 0, 0, 0};
        sceUserServiceGetInitialUser(&p.user_id);
        int (*lnc)(const char *, const char **, LncParam *) = nullptr;
        sceKernelDlsym(h, "sceLncUtilLaunchApp", reinterpret_cast<void **>(&lnc));
        int rc = -1;
        if (lnc)
            rc = lnc(tid.c_str(), nullptr, &p);
        else
        {
            int (*ssl)(const char *, const char **, void *) = nullptr;
            sceKernelDlsym(h, "sceSystemServiceLaunchApp", reinterpret_cast<void **>(&ssl));
            if (ssl)
                rc = ssl(tid.c_str(), nullptr, nullptr);
        }
        PPL_I("gametools", "avvio %s: rc=0x%08x (%s)", tid.c_str(), static_cast<unsigned>(rc), lnc ? "LncUtil" : "SystemService");
        return rc >= 0;''',
        '''        struct LncParam
        {
            std::uint32_t size;
            std::int32_t user_id;
            std::uint32_t app_opt;
            std::uint64_t crash_report;
            std::uint32_t check_flag;
        } p{sizeof(LncParam), -1, 0, 0, 0};
        sceUserServiceGetInitialUser(&p.user_id);
        // v7.96: sceLncUtilLaunchApp e' in libSceLncUtil.sprx (prima si caricava il modulo
        // sbagliato -> dlsym nullo -> SystemService che ritorna 0x80940005).
        int (*lnc)(const char *, const char **, LncParam *) = nullptr;
        const int32_t hl = sceKernelLoadStartModule("/system/common/lib/libSceLncUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
        if (hl >= 0)
            sceKernelDlsym(hl, "sceLncUtilLaunchApp", reinterpret_cast<void **>(&lnc));
        int rc = -1;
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
        }
        if (rc < 0)
        {
            // ripiego 2: ShellCore LaunchByUri (psstore://... o ps4-app://)
            int (*uri)(const char *, void *, int) = nullptr;
            const int32_t hc = sceKernelLoadStartModule("/system/common/lib/libSceShellCoreUtil.sprx", 0, nullptr, 0, nullptr, nullptr);
            if (hc >= 0)
                sceKernelDlsym(hc, "sceShellCoreUtilLaunchByUri", reinterpret_cast<void **>(&uri));
            if (uri)
            {
                const std::string u = "pscid://" + tid; // uri d'avvio generico
                rc = uri(u.c_str(), nullptr, 0);
                via = "ShellCore";
            }
        }
        PPL_I("gametools", "avvio %s: rc=0x%08x (%s)", tid.c_str(), static_cast<unsigned>(rc), via);
        return rc >= 0;''')
save('src/concepts/psplay.cpp', s)
print('patch_v796_b_launch: ok')
