# v7.24: WebUI (porta 2124)
#  - log di ogni richiesta (metodo, percorso, durata; >2 s come avviso): prima il WebUI non
#    lasciava tracce e un blocco non era diagnosticabile dai log
#  - raccordo: tolti i segnaposto di pp_sysbrowser_open / pp_capture_poll / pp_capture_stop,
#    ora implementati davvero da pp_capture.c (v7.23); con --allow-multiple-definition la
#    scelta dipendeva solo dall'ordine dei file
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

w = load('src/ppcore/pp_webui.c')
w = rep(w, '''        fd = accept(listen_fd, (struct sockaddr *)&cli, &clen);
        if (fd < 0) {
            if (errno == EINTR)
                continue;
            break;
        }''', '''        fd = accept(listen_fd, (struct sockaddr *)&cli, &clen);
        if (fd < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        char req_line[160] = "";   /* v7.24: per il log della richiesta */''')
w = rep(w, '''                if (sscanf(pk, "%7s %499s", m0, p0) == 2 && pp_proxy_should_take(p0, ua0)) {''',
        '''                snprintf(req_line, sizeof req_line, "%.7s %.140s", m0[0] ? m0 : "?", p0);
                if (sscanf(pk, "%7s %499s", m0, p0) == 2) snprintf(req_line, sizeof req_line, "%s %.140s", m0, p0);
                if (m0[0] && pp_proxy_should_take(p0, ua0)) {''')
w = rep(w, '''        handle(fd);
        close(fd);
    }''', '''        {
            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            handle(fd);
            close(fd);
            clock_gettime(CLOCK_MONOTONIC, &t1);
            long ms = (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
            extern void pp_log_write(const char*, const char*, const char*, ...);
            pp_log_write("webui", ms > 2000 ? "LENTA" : "req", "%s (%ld ms)", req_line, ms);
        }
    }''')
if '#include <time.h>' not in w:
    w = w.replace('#include <string.h>', '#include <string.h>\n#include <time.h>', 1)
save('src/ppcore/pp_webui.c', w)

g = load('src/ppcore/ppcore_webui_glue.cpp')
g = rep(g, '''int pp_sysbrowser_open(const char *url)
{
    PPL_W("webui", "browser di sistema non disponibile: %s", url ? url : "");
    return -1;
}
''', '''// v7.24: pp_sysbrowser_open / pp_capture_poll / pp_capture_stop sono in pp_capture.c
''')
g = rep(g, '''const char *pp_capture_poll(void)
{
    return nullptr;
}
void pp_capture_stop(void)
{
}
''', '')
save('src/ppcore/ppcore_webui_glue.cpp', g)
print('patch_v724_e_webui: ok')
