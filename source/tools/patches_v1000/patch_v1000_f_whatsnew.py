# v10.00 (f): this version's notes become assets/whatsnew.txt
import os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(ROOT, 'assets'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'files_whatsnew.md'), os.path.join(ROOT, 'assets/whatsnew.txt'))
print('patch_v1000_f_whatsnew: ok')
