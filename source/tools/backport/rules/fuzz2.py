import sys, random, subprocess, tempfile, pathlib
exec(open('/tmp/rv/fuzz.py').read().split('def rnd_fn')[0])   # asm(), T, imports
from ps5bp.core.binary import Binary
from ps5bp.core.rules import wwise71, mapflex_flags
from synth import build_elf
N = 0x2d63f10c
R32 = ['eax', 'ecx', 'edx', 'ebx', 'esi', 'edi', 'r8d', 'r9d', 'r12d', 'r15d']
R64 = ['rax', 'rcx', 'rdx', 'rbx', 'rsi', 'rdi', 'r8', 'r11', 'r14']
def ww_fn(rng):
    out = []
    for _ in range(rng.randint(3, 14)):
        k = rng.randrange(12); r = rng.choice(R32); q = rng.choice(R64)
        v = N if rng.random() < 0.75 else rng.choice([0x0063f108, 0x2d63f10d, N])
        if k == 0: out.append(f'mov {r}, {v:#x}')
        elif k == 1: out.append(f'mov dword ptr [rbp - {rng.choice([8, 0x40, 0x200]):#x}], {v:#x}')
        elif k == 2: out.append(f'mov dword ptr [{q} + {rng.choice([0, 4, 0x80, 0x1000]):#x}], {v:#x}')
        elif k == 3: out.append(f'mov dword ptr [rip + {rng.randrange(0x1000):#x}], {v:#x}')
        elif k == 4: out.append(f'movabs {q}, {(v << 32 | v) if rng.random() < 0.6 else (v << 32 | 0x1234):#x}')
        elif k == 5: out.append(f'movabs {q}, {(0x5678 << 32 | v):#x}')
        elif k == 6: out += [f'mov eax, {v:#x}', f'jmp .L{rng.randrange(3)}']           # lookup-table arm
        elif k == 7: out += ['jmp .L0', f'mov eax, {v:#x}', 'jmp .L1']
        elif k == 8: out.append(f'.long {v:#x}')                                          # raw data in code
        elif k == 9: out.append(f'.byte {rng.randrange(256):#x}, {rng.randrange(256):#x}')
        elif k == 10: out.append(f'add {q}, {rng.randrange(1, 0x7fffffff):#x}')
        else: out.append(f'mov qword ptr [{q} + 8], {rng.choice([N, 0x1234]):#x}')
    return out + ['.L0:', 'nop', '.L1:', 'nop', '.L2:', 'ret']
def mf_fn(rng):
    out = ['push rbp', 'mov rbp, rsp']
    if rng.random() < 0.7:   # biased: the flag write, then 0..14 instructions (around the 12-instruction window), then the call
        noise = ['mov rdi, rbx', 'mov esi, 0x1000', 'mov edx, 3', 'nop', 'mov rax, rdx', 'mov r8, r9', 'lea rdx, [rbp - 0x10]']
        out.append('mov ecx, 0x8000')
        out += [rng.choice(noise + (['xor ecx, ecx', 'mov rcx, rax'] if rng.random() < 0.15 else [])) for _ in range(rng.randint(0, 14))]
        return out
    for _ in range(rng.randint(0, 3)):
        out.append(rng.choice(['mov ecx, 0x8000', 'mov ecx, 0', 'xor ecx, ecx', 'mov rcx, rax', 'lea rcx, [rbp - 8]', 'mov cl, 1', 'push rcx', 'pop rcx', 'mov edx, 0x8000', 'nop']))
        out += [rng.choice(['mov rdi, rbx', 'mov esi, 0x1000', 'mov edx, 3', 'nop', 'mov rax, rdx', 'add rsp, 8', 'sub rsp, 8'])] * rng.randint(0, 6)
    return out
rng = random.Random(int(sys.argv[1])); NC = int(sys.argv[2]); tmp = pathlib.Path(tempfile.mkdtemp()); same = diff = rows = 0; per = {}
for n in range(NC):
    which = 'ww' if n % 2 == 0 else 'mf'
    if which == 'ww':
        code = asm(ww_fn(rng))
        if code is None: continue
        g = T.game(tmp / f'g{n}', T.mkspec(['rTXw65xmLIA'], {0x100: code}, size=0x100 + len(code) + 0x40))
    else:
        parts = b''; at = 0x100
        for f in range(rng.randint(1, 3)):
            pre = asm(mf_fn(rng)); pre = pre if pre is not None else b''
            fn = pre + T.call(at + len(pre), T.PLT0) + bytes.fromhex('5dc3') + b'\xcc' * rng.choice([0, 2, 16])
            parts += fn; at += len(fn)
        g = T.game(tmp / f'g{n}', T.mkspec(['4h6F1LLbTiw'], {0x100: parts}, size=0x100 + len(parts) + 0x40))
    eb = g / 'eboot.bin'; b = Binary.load(eb)
    py = ''.join('%x %x %d\n' % r for r in wwise71.sites(b, 0x400000)) if which == 'ww' else ''.join('%x\n' % v for v in mapflex_flags.sites(b, 0x400000))
    c = subprocess.run(['/tmp/ufs/mkffpkg', '--bp-rules', str(eb), which, '400000'], capture_output=True, text=True).stdout
    rows += py.count("\n"); per[which] = per.get(which, 0) + py.count("\n")
    if py == c: same += 1
    else:
        diff += 1
        if diff <= 3: print('DIFF', which, '\n py:', py.strip().replace('\n', ' | '), '\n c :', c.strip().replace('\n', ' | '))
print(f'fuzz2 seed {sys.argv[1]}: {same} identical, {diff} different; {rows} rows found by ps5bp {per}')
