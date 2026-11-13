# v8.13 (e): background service - rest mode when every download is done
# A watcher thread in ppdl checks every 20 s: if /data/ps_play/config/standby_after.txt exists,
# something was downloading since then, and now no download or torrent is running (paused by the
# download hours counts as still to do), after a minute of quiet it removes the file and puts the
# console in rest mode (sceSystemStateMgrEnterStandby). Works with the app closed.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
m = load('tools/ppdl/ppdl_main.c')
m = rep(m, '''int main(void)
{''', '''/* ---- v8.13: rest mode when every download is done ---- */
int sceSystemStateMgrEnterStandby(void);
static void *standby_watch(void *arg)
{
    (void)arg;
    int seen_work = 0, idle_ticks = 0;
    for (;;)
    {
        sleep(20);
        if (access("/data/ps_play/config/standby_after.txt", F_OK) != 0) { seen_work = 0; idle_ticks = 0; continue; }
        int busy = 0;
        static pp_dl_info items[PP_DL_MAX_ITEMS];
        const int n = pp_dl_list(items, PP_DL_MAX_ITEMS);
        for (int i = 0; i < n; ++i)
            if (items[i].state == PP_DL_QUEUED || items[i].state == PP_DL_ACTIVE ||
                (items[i].state == PP_DL_PAUSED && strstr(items[i].err, "download hours")))
                busy = 1;
        for (int sl = 0; sl < 3 && !busy; ++sl)
        {
            pp_bt_dl_status st;
            memset(&st, 0, sizeof(st));
            if (pp_bt_dl_slot_status(sl, &st) == 0 && st.status >= 1 && st.status <= 3 && st.progress < 100)
                busy = 1;
        }
        if (busy) { seen_work = 1; idle_ticks = 0; continue; }
        if (!seen_work) continue;          /* nothing was downloading: do not sleep right away */
        if (++idle_ticks < 3) continue;    /* about a minute of quiet */
        remove("/data/ps_play/config/standby_after.txt");
        ppdl_log("downloads finished: rest mode");
        sceSystemStateMgrEnterStandby();
        seen_work = 0; idle_ticks = 0;
    }
    return NULL;
}

int main(void)
{''')
m = rep(m, '''    pp_dl_engine_init(); /* ricarica la coda e riprende i download interrotti */''',
        '''    pp_dl_engine_init(); /* ricarica la coda e riprende i download interrotti */
    { pthread_t sw; if (pthread_create(&sw, NULL, standby_watch, NULL) == 0) pthread_detach(sw); } /* v8.13 */''')
if '#include <pthread.h>' not in m:
    m = m.replace('#include "pp_bt_download.h"', '#include "pp_bt_download.h"\n#include <pthread.h>\n#include <unistd.h>', 1)
save('tools/ppdl/ppdl_main.c', m)
HERE = os.path.dirname(os.path.abspath(__file__))
shutil.copyfile(os.path.join(HERE, 'files', 'ppdl.elf'), os.path.join(ROOT, 'tools/ppdl/ppdl.elf'))  # built with -lSceSystemService
print('patch_v813_e_service_standby: ok')
