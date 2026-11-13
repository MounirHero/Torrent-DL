# v8.04 (d): scanner cookie - diagnostica e riconoscimento del browser piu' largo
# Nei log lo scanner non ha mai trovato il processo del browser ("WebKit non trovato"): i nomi
# cercati non corrispondono a questo firmware. Ora:
#  - oltre ai nomi noti, accetta qualsiasi processo con "web" nel nome (escluso PS Play)
#  - la prima volta che non lo trova scrive nel log l'elenco dei processi (pid e nomi letti ai
#    due offset), cosi' il prossimo log dice il nome giusto
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/ppcore/pp_browser_cookie.c')
s = rep(s, '''    static const char *targets[] = { "SceWebProcessM", "SceWebContent", "SceNetFront", "WebContent", NULL };
    int best = -1;
    for (uint8_t *p = buf; p + 100 < buf + sz; ) {
        int ksz = *(int *)p;
        if (ksz < 100 || ksz > 4096) break;
        pid_t pid = *(pid_t *)(p + 72);
        for (int fi = 0; fi < 2 && best < 0; fi++) {
            int off = fi == 0 ? 447 : 595;
            if (p + off + 20 > buf + sz) break;
            const char *nm = (const char *)(p + off);
            for (int ti = 0; targets[ti]; ti++)
                if (strncmp(nm, targets[ti], strlen(targets[ti])) == 0) { best = (int)pid; break; }
        }
        p += ksz;
    }
    free(buf);
    return best;''', '''    static const char *targets[] = { "SceWebProcessM", "SceWebContent", "SceNetFront", "WebContent", NULL };
    static int dumped = 0;
    int best = -1, loose = -1;
    char dump[2048]; size_t dl = 0; dump[0] = 0;
    for (uint8_t *p = buf; p + 100 < buf + sz; ) {
        int ksz = *(int *)p;
        if (ksz < 100 || ksz > 4096) break;
        pid_t pid = *(pid_t *)(p + 72);
        for (int fi = 0; fi < 2; fi++) {
            int off = fi == 0 ? 447 : 595;
            if (p + off + 20 > buf + sz) break;
            char nm[20]; memcpy(nm, p + off, 19); nm[19] = 0;
            for (int ti = 0; targets[ti] && best < 0; ti++)
                if (strncmp(nm, targets[ti], strlen(targets[ti])) == 0) best = (int)pid;
            /* v8.04: riconoscimento largo: "web" nel nome, escluso PS Play */
            char lw[20]; for (int k = 0; k < 20; k++) lw[k] = (char)((nm[k] >= 'A' && nm[k] <= 'Z') ? nm[k] + 32 : nm[k]);
            if (loose < 0 && strstr(lw, "web") && !strstr(lw, "psplay") && !strstr(lw, "eboot"))
                loose = (int)pid;
            if (!dumped && nm[0] >= 32 && dl + 40 < sizeof(dump))
                dl += (size_t)snprintf(dump + dl, sizeof(dump) - dl, "%d:%s%s ", (int)pid, fi ? "t=" : "", nm);
        }
        p += ksz;
    }
    free(buf);
    if (best < 0) best = loose;
    if (best < 0 && !dumped) { dumped = 1; BCK_LOG("processi (pid:nome, t=thread): %s", dump); }
    return best;''')
save('src/ppcore/pp_browser_cookie.c', s)
print('patch_v804_d_bck_diag: ok')
