# v7.45: diagnosi Wine - mappature JIT separate (dai risultati della v7.44 sulla console)
# La v7.44 ha dimostrato che l'API JIT FUNZIONA: create, alias e map hanno restituito 0.
# Pero' le due mappature finivano sullo stesso indirizzo (0x900000000): la seconda (scrivibile)
# sostituiva la prima, quindi saltarci sopra era un crash.
#  - gli handle JIT sono descrittori di file: ora due mmap() separate (RX dall'handle, RW
#    dall'alias); ripiego con sceKernelJitMapSharedMemory e indirizzi distinti
#  - prima di eseguire si verifica che i due indirizzi siano diversi e che il codice sia
#    visibile dalla mappatura eseguibile: senza queste condizioni il payload non salta
#  - le prove innocue (spazio di indirizzi, memoria, dlopen) girano PRIMA, cosi' un eventuale
#    crash non nasconde piu' le altre risposte
# L'app non cambia: invia gia' il payload con R3 nella pagina Sviluppatore (v7.44).
import os, shutil, subprocess

ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))

sdk = os.environ.get('PS5_PAYLOAD_SDK', os.path.join(ROOT, '.deps/native/ps5-payload-sdk'))
cc = os.path.join(sdk, 'bin/prospero-clang')
out = os.path.join(HERE, 'winecheck.elf')
try:  # ricompila se l'SDK dei payload e' utilizzabile, altrimenti usa l'ELF degli script
    subprocess.check_call([cc, '-Wall', '-g', '-rdynamic', '-o', out,
                           os.path.join(HERE, 'winecheck_payload.c')])
except Exception as e:
    assert os.path.exists(out), 'winecheck.elf mancante e compilazione non riuscita: %s' % e
    print("  (uso winecheck.elf gia' compilato)")

os.makedirs(os.path.join(ROOT, 'assets/payloads'), exist_ok=True)
shutil.copyfile(out, os.path.join(ROOT, 'assets/payloads/winecheck.elf'))
print('patch_v745_a_payload: ok (payload aggiornato)')
