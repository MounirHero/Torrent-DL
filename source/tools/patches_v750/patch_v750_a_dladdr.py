# v7.50: Wine - prima accensione riuscita a meta', e la correzione
# Sulla console: ntdll.so si e' CARICATA e __wine_main e' stato chiamato (dlopen -> 88001aa80,
# entry -> 2000489c0). Wine si e' fermato su "cannot get path to ntdll.so": usa dladdr() per
# scoprire da dove e' stata caricata la libreria, e nello strato PS5 quella funzione era uno
# stub che restituiva "non trovato".
#  - dladdr ora e' implementata con l'API dei moduli della PS5
#    (sceKernelGetModuleInfoFromAddr), che dà il percorso del modulo che contiene un indirizzo
#  - riserva: la variabile WINE_NTDLL_SO, impostata dal payload prima dell'avvio
# Aggiornati: ntdll.so (nell'albero su /data/ps_play/wine) e assets/payloads/winerun.elf.
import os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
shutil.copyfile(os.path.join(HERE, 'winerun.elf'), os.path.join(ROOT, 'assets/payloads/winerun.elf'))
print('patch_v750_a_dladdr: ok (payload aggiornato; app invariata)')
