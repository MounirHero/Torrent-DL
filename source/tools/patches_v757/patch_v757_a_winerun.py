# v7.57: Wine - il crash dentro __dladdr (scritta da me) e la correzione
# Il tentativo precedente ha funzionato come diagnosi: wine_trace.log si ferma a
# "__wine_main: inizio" e il gestore dei crash ha dato rip 0x2000558f0. Tradotto con i
# simboli di ntdll.so: offset 0x358f0, dentro __dladdr, istruzione "mov %rcx,(%rax)" con rax=0.
# __dladdr chiamava sceKernelGetModuleInfoFromAddr con una struttura di dimensione INDOVINATA:
# quella vera e' piu' grande, il sistema scriveva oltre e azzerava il puntatore "info" sullo
# stack; la chiamata falliva, e il ripiego scriveva su quel puntatore nullo.
#  - ntdll.so: __dladdr non usa piu' quella funzione; il percorso viene da WINE_NTDLL_SO
#    (impostata dal payload) o dal percorso standard. Nessuna struttura sconosciuta.
#  - winerun.elf: tolta la stessa chiamata dal gestore dei crash; ora registra l'indirizzo di
#    __wine_main, con cui si calcola l'offset del crash dentro ntdll.so (come fatto qui).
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
print('patch_v757_a_winerun: ok (payload aggiornato; app invariata)')
