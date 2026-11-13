# v9.16 (b): the folders the new page QRs open exist from the start (/data/ps_play/music is scanned by scan_music,
#  depth 3 under the data root; /data/ps_play/roms by the emulators) - otherwise the phone would open a missing folder.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
p = load('src/concepts/psplay.cpp')
p, n = re.subn(r'(\n( +)psplay::plog\("boot", "PS Play Native GL v[0-9.]+ avviato, root=" \+ psplay::data_root\(\)\);\n)',
               r'\1\2::mkdir(psplay::dp("/data/ps_play/music"), 0777); // v9.16: folders opened by the page QR codes\n'
               r'\2::mkdir(psplay::dp("/data/ps_play/roms"), 0777);\n', p)
assert n == 1, n
save('src/concepts/psplay.cpp', p)
print('patch_v916_b_qr_folders: ok')
