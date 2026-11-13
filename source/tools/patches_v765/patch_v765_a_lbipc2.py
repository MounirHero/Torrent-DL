# v7.65: Ladybird fase 3 - prova IPC v2, che non si ferma al primo ostacolo
# Risultato della v1 sulla console: bind() del socket locale in /data/ps_play/ladybird/ipc
# fallisce con errno 45 (EOPNOTSUPP). La v1 concludeva subito "servono i thread": troppo
# presto, perche' non aveva provato altre cartelle, ne' TCP, ne' il lancio del secondo payload.
# La v2:
#  1. prova il socket locale in /data/ps_play/ladybird/ipc, /tmp, /system_tmp, /user/temp,
#     /data, /user/data, registrando il codice d'errore di ognuna
#  1b. se nessuna funziona usa TCP su 127.0.0.1 (porta scelta dal sistema)
#  2. lancia comunque il figlio tramite elfldr (la domanda decisiva)
#  4. con il socket locale passa i descrittori (SCM_RIGHTS); in ogni caso prova la memoria
#     condivisa PER NOME (shm_open con nome, file in /data), l'unica possibile con TCP
#  5. verso opposto, per descrittore e per nome; 6. velocita'
#  Verdetto: A = IPC di Ladybird cosi' com'e'; B = processi separati con trasporto adattato
#  (TCP + memoria per nome); C = thread.
# Provata sul PC in entrambi i casi (socket locali disponibili, e TCP forzato per simulare la
# PS5): verdetti A e B corretti, ASan/UBSan puliti.
import os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
shutil.copyfile(os.path.join(HERE, 'lbipc_parent.elf'), os.path.join(ROOT, 'assets/payloads/lbipc_parent.elf'))
print('patch_v765_a_lbipc2: ok (payload aggiornato; app invariata)')
