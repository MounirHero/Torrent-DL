# PS Play v10.01: every sound effect in ONE file (assets/audio/sfx.bank) instead of ~170 loose WAVs in the app folder,
# so copying, updating and deleting PS Play is faster. Read by audio::SoundBank::load (src/audio/cues.cpp), which falls
# back to the folders when the bank is missing.
# Format (little endian):  "PPSFXB1\n"  u32 count  { u16 name_len  name "<set>/<file>.wav"  u32 size }*count  data...
# The data of each entry follows in the same order. Only .wav files are packed (the index.txt files are not needed).
# Usage: python3 tools/make_sfx_bank.py <assets/audio/sfx folder> <output sfx.bank>
import os, struct, sys

src, out = sys.argv[1], sys.argv[2]
entries = []
for s in sorted(os.listdir(src)):
    d = os.path.join(src, s)
    if not os.path.isdir(d):
        continue
    for f in sorted(os.listdir(d)):
        if f.lower().endswith('.wav') and os.path.isfile(os.path.join(d, f)):
            with open(os.path.join(d, f), 'rb') as fh:
                entries.append((s + '/' + f, fh.read()))
os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
with open(out, 'wb') as o:
    o.write(b'PPSFXB1\n')
    o.write(struct.pack('<I', len(entries)))
    for name, data in entries:
        n = name.encode()
        o.write(struct.pack('<H', len(n)))
        o.write(n)
        o.write(struct.pack('<I', len(data)))
    for _, data in entries:
        o.write(data)
print('sfx.bank: %d sounds, %.1f MB' % (len(entries), os.path.getsize(out) / 1048576.0))
