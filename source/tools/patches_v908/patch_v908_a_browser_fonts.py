# v9.08 (a): browser - "Unable to initialise the font system" on the console.
#  Cause (reproduced on a PC with an LD_PRELOAD that makes realpath()/stat() fail like the PS5 sandbox on /app0):
#  NetSurf found files with realpath() and resource folders with stat(), so it found no font at all. NetSurf is patched
#  (tools/netsurf/psplay/patch_filepath_psplay.py, patch_file_fetcher_psplay.py; libnetsurf_fb.a rebuilt): access(),
#  opendir(), open()+fstat() fallbacks. Here: NetSurf's own messages go to /data/ps_play/logs/netsurf.log.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        PPL_I("browser", "NetSurf thread start");
        netsurf_fb_main(7, argv);''', '''        PPL_I("browser", "NetSurf thread start");
        if (std::freopen(psplay::dp("/data/ps_play/logs/netsurf.log"), "w", stderr) != nullptr) // v9.08: NetSurf's messages
            std::setvbuf(stderr, nullptr, _IONBF, 0);
        netsurf_fb_main(7, argv);''')
save('src/concepts/psplay.cpp', s)
print('patch_v908_a_browser_fonts: ok')
