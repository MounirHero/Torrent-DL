# v7.78 (a): motore di download - percorso della coda sovrascrivibile
# Il servizio di download in background (tools/ppdl) compila lo stesso motore con una coda
# sua (-DPP_DL_QUEUE_FILE=...): app e servizio non devono mai scaricare gli stessi file.
# Nell'app non cambia nulla (stesso percorso di prima).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/ppcore/pp_dl_engine.c')
old = '#define PP_DL_QUEUE_FILE         "/data/ps_play/logs/queue.db"\n'
assert s.count(old) == 1
s = s.replace(old, '#ifndef PP_DL_QUEUE_FILE /* v7.78: il servizio ppdl usa una coda sua */\n' + old + '#endif\n')
save('src/ppcore/pp_dl_engine.c', s)
print('patch_v778_a_engine_queue: ok')
