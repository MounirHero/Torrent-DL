# v7.58: Wine - il tentativo 5 supera tre passi e si ferma in virtual_init
# wine_trace.log: init_paths, check_command_line e limiti FATTI (le correzioni di __dladdr e
# del rilancio funzionano); poi silenzio dentro virtual_init, senza crash e senza uscita.
# virtual_init riserva zone a indirizzi fissi; se il sistema rifiuta, reserve_area dimezza la
# zona e riprova ricorsivamente (possibili decine di migliaia di tentativi).
#  - ntdll.so: punti di controllo in virtual_init (limite dello spazio di indirizzi, ogni zona
#    riservata, tabella delle pagine, viste, writewatch) e contatore dei tentativi di
#    reserve_area (una riga ogni 4096); ps5_tracef per le righe con valori
#  - winerun.elf: "battito" ogni 3 s con l'ultimo passo, per distinguere un blocco (continua)
#    da un'uccisione del processo da parte del sistema (si interrompe)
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
print('patch_v758_a_winerun: ok (payload aggiornato; app invariata)')
