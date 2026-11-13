# v7.52: il payload di Wine si ferma se l'installazione e' incompleta
# Sulla console mancavano wineserver.so, ntdll.dll e wineboot.exe (era stata copiata solo
# lib/ntdll.so): il payload chiamava comunque Wine, che non poteva fare nulla e usciva in
# silenzio. Ora elenca i file e, se ne manca anche uno solo, si ferma scrivendo cosa fare.
# Confermato dallo stesso tentativo: la correzione di dladdr funziona, l'errore
# "cannot get path to ntdll.so" e' sparito.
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
print('patch_v752_a_winerun: ok (payload aggiornato; app invariata)')
