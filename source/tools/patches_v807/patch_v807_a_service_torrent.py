# v8.07 (a): il servizio in background ospita anche il motore torrent (versione 3)
# Finora libtransmission girava dentro l'app: chiudendo l'app i torrent si fermavano. Ora il
# servizio ppdl incorpora pp_bt_download.c + libtransmission e offre i comandi:
#   TADD <magnet> <dir>        -> "OK <slot>"      avvia un magnet
#   TFILE <file.torrent> <dir> -> "OK <slot>"      avvia un file .torrent
#   TLIST                      -> righe con slot, stato, %, peer, pronto%, kB/s, nome, percorso
#   TPAUSE <slot> <0|1>  TSTOP <slot>  TPOS <slot> <MB>  TSEED <0|1>
# I campi sono separati da TAB e la lista finisce con ".".
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
import shutil
HERE = os.path.dirname(os.path.abspath(__file__))
# parte sempre dal sorgente v2 incluso nella patch (cosi' si puo' rilanciare)
shutil.copyfile(os.path.join(HERE, 'files', 'ppdl_main_v2_base.c'), os.path.join(ROOT, 'tools/ppdl/ppdl_main.c'))
shutil.copyfile(os.path.join(HERE, 'files', 'ppdl_support.c'), os.path.join(ROOT, 'tools/ppdl/ppdl_support.c'))
m = load('tools/ppdl/ppdl_main.c')
m = rep(m, '#define PPDL_VERSION "2" /* v8.02: ADD con resolve, campi vuoti */',
        '#define PPDL_VERSION "3" /* v8.07: + motore torrent nel servizio */\n#include "pp_bt_download.h"')
m = rep(m, '''    else if (strcmp(line, "QUIT") == 0) { reply(fd, "OK\\n"); return 1; }''',
        '''    /* ---- v8.07: torrent ---- */
    else if (strncmp(line, "TADD\\t", 5) == 0 || strncmp(line, "TFILE\\t", 6) == 0)
    {
        const int is_file = line[1] == 'F';
        char *arg = line + (is_file ? 6 : 5);
        char *tab = strchr(arg, '\\t');
        const char *dir = "/data/ps_play/torrents";
        if (tab) { *tab = 0; if (tab[1]) dir = tab + 1; }
        pp_mkdir_p(dir);
        const int sl = is_file ? pp_bt_dl_start_torrent_file(arg, dir)
                               : pp_bt_dl_start_magnet(arg, dir);
        snprintf(out, sizeof(out), sl >= 0 ? "OK %d\\n" : "ERR %d\\n", sl);
        reply(fd, out);
        ppdl_log("torrent %s -> slot %d", is_file ? "file" : "magnet", sl);
    }
    else if (strcmp(line, "TLIST") == 0)
    {
        for (int sl = 0; sl < 3; ++sl)
        {
            pp_bt_dl_status st;
            memset(&st, 0, sizeof(st));
            if (pp_bt_dl_slot_status(sl, &st) != 0) continue;
            const char *sp = pp_bt_dl_slot_stream_path(sl);
            char row[1200];
            snprintf(row, sizeof(row), "%d\\t%d\\t%d\\t%d\\t%d\\t%.0f\\t%d\\t%s\\t%s\\t%s\\n",
                     sl, st.status, st.progress, st.peers_connected, st.ready_percent,
                     (double)st.down_speed_kbps, st.paused, st.name, sp ? sp : "", st.error_msg);
            reply(fd, row);
        }
        reply(fd, ".\\n");
    }
    else if (strncmp(line, "TPAUSE ", 7) == 0)
    { int a = 0, b = 0; sscanf(line + 7, "%d %d", &a, &b); pp_bt_dl_slot_pause(a, b); reply(fd, "OK\\n"); }
    else if (strncmp(line, "TSTOP ", 6) == 0)
    { pp_bt_dl_slot_stop(atoi(line + 6)); reply(fd, "OK\\n"); }
    else if (strncmp(line, "TPOS ", 5) == 0)
    { int a = 0; long long b = 0; sscanf(line + 5, "%d %lld", &a, &b); pp_bt_dl_set_stream_pos(a, b * 1048576LL); reply(fd, "OK\\n"); }
    else if (strncmp(line, "TSEED ", 6) == 0)
    { pp_bt_dl_seed_pause(atoi(line + 6)); reply(fd, "OK\\n"); }
    else if (strcmp(line, "QUIT") == 0) { reply(fd, "OK\\n"); return 1; }''')
save('tools/ppdl/ppdl_main.c', m)
shutil.copyfile(os.path.join(HERE, 'files', 'ppdl.elf'), os.path.join(ROOT, 'tools/ppdl/ppdl.elf'))
print('patch_v807_a_service_torrent: ok')
