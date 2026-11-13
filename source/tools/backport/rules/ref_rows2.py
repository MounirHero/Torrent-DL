import sys; sys.path.insert(0, '/tmp/bk/ps5-backport-toolkit-master')
from ps5bp.core.binary import Binary
from ps5bp.core.rules import wwise71, mapflex_flags
path, which, base = sys.argv[1], sys.argv[2], int(sys.argv[3], 16)
b = Binary.load(path)
if which == 'ww':
    for ins, imm, n in wwise71.sites(b, base): print('%x %x %d' % (ins, imm, n))
else:
    for va in mapflex_flags.sites(b, base): print('%x' % va)
