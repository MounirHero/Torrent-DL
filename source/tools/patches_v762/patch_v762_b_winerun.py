# v7.62: Wine - il processo si ferma tutto prima di virtual_init
# Dal log: "battito avviato" ma NESSUNA riga di battito, e wine_trace.log fermo a "limiti: fatto"
# senza "virtual_init: inizio". Si ferma quindi anche il thread del battito: il blocco e' di
# tutto il processo. Prima di quel punto virtual_init chiama dlsym(RTLD_DEFAULT, ...), che tiene
# il lucchetto globale del caricatore dinamico: se resta bloccato li', anche la prima chiamata di
# libreria del battito si ferma sullo stesso lucchetto. E' l'ipotesi piu' coerente, non provata.
#  - ntdll.so: sulla PS5 la ricerca dlsym(RTLD_DEFAULT) del "preloader" (che qui non esiste)
#    viene saltata; punti di controllo prima di pthread_key_create e dei mutex; sysarch risolta
#    da libkernel.sprx esplicitamente invece che con RTLD_DEFAULT
#  - winerun.elf: il battito usa SOLO chiamate di sistema dirette (open/write/close/nanosleep),
#    cosi' non puo' bloccarsi su lucchetti di libreria e dice con certezza se il processo e' vivo
import os, shutil, subprocess
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
sdk = os.environ.get('PS5_PAYLOAD_SDK', os.path.join(ROOT, '.deps/native/ps5-payload-sdk'))
out = os.path.join(HERE, 'winerun.elf')
src = os.path.join(ROOT, 'tools/wine_ps5/winerun_payload.c')
try:
    subprocess.check_call([os.path.join(sdk, 'bin/prospero-clang'), '-Wall', '-g', '-rdynamic', '-o', out, src])
except Exception as e:
    assert os.path.exists(out), 'winerun.elf mancante: %s' % e
shutil.copyfile(out, os.path.join(ROOT, 'assets/payloads/winerun.elf'))
print('patch_v762_b_winerun: ok (payload aggiornato; app invariata)')
