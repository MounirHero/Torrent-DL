# v9.24 (e): the web panel lives inside the eboot (src/ppcore/webui_v2.h, generated from webui/ by
#  tools/gen_webui_v2.py) - regenerate it so the remote and Classic panel changes of (a)(d) reaches the console.
import os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
subprocess.check_call([sys.executable, os.path.join(HERE, '..', 'gen_webui_v2.py'), ROOT])
assert 'rsticks' in open(os.path.join(ROOT, 'src/ppcore/webui_v2.h'), encoding='utf-8').read()
print('patch_v924_e_webui_regen: ok')
