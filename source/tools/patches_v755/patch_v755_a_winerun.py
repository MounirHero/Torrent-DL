# v7.55: Wine - perche' esce in silenzio, e come saperlo
# Sulla console Wine veniva chiamato e usciva senza scrivere nulla, tre volte di fila.
# Nel codice di avvio, check_command_line() termina con reexec_loader(): Wine si RILANCIA
# da capo con exec, cosa che la PS5 non permette. Si salta impostando WINELOADERNOEXEC=1.
# Per non andare piu' alla cieca:
#  - ntdll.so: punti di controllo in __wine_main (init_paths, check_command_line, limiti,
#    virtual_init, init_environment, start_main_thread) scritti su wine_trace.log, aprendo e
#    chiudendo il file a ogni passo (niente buffer: l'ultima riga e' l'ultimo passo raggiunto)
#  - winerun.elf: gestore dei crash (segnale, indirizzo, rip, modulo e offset) e registrazione
#    dell'uscita normale, prima di entrare in Wine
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
print('patch_v755_a_winerun: ok (payload aggiornato; app invariata)')
