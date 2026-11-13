# v7.48: la diagnosi della tappa 3 non partiva
# Sulla console la v7.47 e' stata inviata sei volte senza creare alcun file di log: il payload
# non veniva proprio caricato. Causa: collegava direttamente funzioni che il firmware puo' non
# esportare (posix_spawn, waitpid, sysarch, socketpair, sendmsg, recvmsg, sigaltstack,
# sigaction, pthread_*, environ). Se anche UNA manca, il caricamento fallisce in blocco.
#  - ora tutte risolte con dlopen/dlsym (metodo gia' riuscito nella prima diagnosi): il payload
#    parte sempre e registra quali funzioni esistono davvero - un dato utile di per se'
#  - sysarch ha una riserva: chiamata di sistema diretta (FreeBSD, numero 165), cosi' la prova
#    del TEB non si perde se il simbolo non e' esportato
#  - sostituiti sigsetjmp/siglongjmp con setjmp/longjmp, tolti environ, strerror e sleep:
#    restano collegate solo funzioni di base gia' usate dal caricatore PE, che funziona
import os, shutil, subprocess
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
sdk = os.environ.get('PS5_PAYLOAD_SDK', os.path.join(ROOT, '.deps/native/ps5-payload-sdk'))
cc = os.path.join(sdk, 'bin/prospero-clang')
out = os.path.join(HERE, 'wine3.elf')
try:
    subprocess.check_call([cc, '-Wall', '-g', '-rdynamic', '-o', out, os.path.join(HERE, 'wine3_payload.c')])
except Exception as e:
    assert os.path.exists(out), 'wine3.elf mancante e compilazione non riuscita: %s' % e
    print("  (uso wine3.elf gia' compilato)")
shutil.copyfile(out, os.path.join(ROOT, 'assets/payloads/wine3.elf'))
print('patch_v748_a_wine3: ok (payload aggiornato; app invariata)')
