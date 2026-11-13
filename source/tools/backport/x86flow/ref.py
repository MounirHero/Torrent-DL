import sys; sys.path.insert(0, '/tmp/bk/ps5-backport-toolkit-master')
from ps5bp.core import x86flow as xf
img, base = open(sys.argv[1], 'rb').read(), int(open(sys.argv[2]).read(), 16)
def read(va, n):
    o = va - base; out = bytearray(n)
    if o < len(img) and o + n > 0:
        s = max(0, o); e = min(len(img), o + n); out[s - o:e - o] = img[s:e]
    return bytes(out)
def fmt(i):
    return '%x %d %s|%s|%s r=%s w=%s t=%s rip=%s d=%d m=%d st=%d src=%s' % (i.address, i.size, i.mnemonic, i.op_str, i.bytes.hex(),
        ','.join(sorted(i.reads)), ','.join(sorted(i.writes)), '-' if i.target is None else '%x' % i.target,
        '-' if i.rip_target is None else '%x' % i.rip_target, i.disp_offset, i.imm_offset, i.mem_store, i.store_src)
mode = sys.argv[3]
ins = xf.decode(img, base)
if mode == 'decode':
    for i in ins: print(fmt(i))
else:
    samples = sorted({i.address for k, i in enumerate(ins) if k % 97 == 0} | {i.target for i in ins if i.mnemonic == 'call' and i.target is not None and base <= i.target < base + len(img)})
    open(sys.argv[4], 'w').write('\n'.join('%x' % v for v in samples))
    for va in samples:
        f = xf.function_at(read, va)
        try: k = f.index(va)
        except KeyError: k = -1
        print('F %x start=%x n=%d sum=%x k=%d' % (va, f.start, len(f.insns), sum(i.address for i in f.insns) & 0xffffffffffff, k))
        if k < 0 or mode != 'flow': continue
        for r in ('rdi', 'rsi', 'rdx', 'rcx', 'rax', 'r8'):
            lw = xf.last_write(f, r, k); iw = xf.imm_written(f, r, k); rb = xf.read_before_write(f, r, k)
            defs, roots = xf.def_chain(f, r, k)
            print('  %s lw=%s imm=%s rbw=%s defs=%s roots=%s' % (r, lw, '-' if iw is None else '%x' % iw, rb, ','.join(map(str, defs)), ','.join(sorted('%s:%s' % x for x in roots))))
