# differential fuzz: random functions (llvm-mc) inside ps5bp's synthetic games; ps5bp's sites() vs PS Play's CLI
import sys, os, random, subprocess, tempfile, pathlib
root = '/tmp/bk/ps5-backport-toolkit-master'; sys.path.insert(0, '/tmp/pt'); sys.path.insert(0, root); sys.path.insert(0, root + '/tests')
import test_phase10cb as T
from ps5bp.core.binary import Binary
from ps5bp.core.rules import gamepresets, savedata_prepare
MC = '/home/claude/llvm18/bin/llvm-mc'; OC = '/home/claude/llvm18/bin/llvm-objcopy'
REGS = ['rax', 'rcx', 'rdx', 'rdi', 'rbx', 'r8', 'r9']
R32 = {'rax': 'eax', 'rcx': 'ecx', 'rdx': 'edx', 'rdi': 'edi', 'rbx': 'ebx', 'r8': 'r8d', 'r9': 'r9d', 'rsi': 'esi'}
def asm(lines):
    with tempfile.TemporaryDirectory() as d:
        s = pathlib.Path(d) / 'a.s'; o = pathlib.Path(d) / 'a.o'; b = pathlib.Path(d) / 'a.bin'
        s.write_text('.intel_syntax noprefix\n' + '\n'.join(lines) + '\n')
        r = subprocess.run([MC, '-triple=x86_64', '-filetype=obj', '-o', str(o), str(s)], capture_output=True, text=True)
        if r.returncode: return None
        subprocess.run([OC, '-O', 'binary', '--only-section=.text', str(o), str(b)], check=True)
        return b.read_bytes()
def rnd_fn(rng, which):
    slots = [0x50, 0x48, 0x40, 0x30]; X = rng.choice(slots)
    vals = [0x30, 0x28, 0x31, 0] if which == 'gp' else [0, 2, 3, 6, 7]
    out = ['push rbp', 'mov rbp, rsp']
    if rng.random() < 0.6:   # biased: a near-valid request first (the PATCH / DONE branches), then noise
        if which == 'gp': out.append(f'mov qword ptr [rbp - {X:#x}], {rng.choice([0x30, 0x30, 0x28]):#x}')
        else:
            if rng.random() < 0.4: out += ['xorps xmm0, xmm0', f'movups xmmword ptr [rbp - {X:#x}], xmm0']
            out.append(f'mov dword ptr [rbp - {X - 4:#x}], {rng.choice([2, 3, 6, 0]):#x}')
        if rng.random() < 0.5: out += [f'lea rax, [rbp - {X:#x}]', 'mov rsi, rax'] if rng.random() < 0.5 else [f'lea rsi, [rbp - {X:#x}]']
    for _ in range(rng.randint(0, 6) if rng.random() < 0.6 else rng.randint(2, 12)):
        r, r2 = rng.choice(REGS), rng.choice(REGS + ['rsi']); x = rng.choice(slots)
        k = rng.randrange(14)
        if k == 0: out.append(f'mov qword ptr [rbp - {x:#x}], {rng.choice(vals):#x}')
        elif k == 1: out.append(f'mov dword ptr [rbp - {x - (4 if which == "sdp" else 0):#x}], {rng.choice(vals):#x}')
        elif k == 2: out.append(f'lea {r}, [rbp - {x:#x}]')
        elif k == 3: out.append(f'mov {r}, {r2}')
        elif k == 4: out.append(f'{rng.choice(["add", "sub"])} {r}, {rng.choice([4, 8, 0x10])}')
        elif k == 5: out.append(f'mov qword ptr [{r}], {rng.choice(vals):#x}')
        elif k == 6: out.append(f'mov dword ptr [{r} + 4], {rng.choice(vals):#x}')
        elif k == 7: out.append(f'xor {R32[r]}, {R32[r]}')
        elif k == 8: out.append(f'mov {R32[r]}, 0')
        elif k == 9: out.append(rng.choice(['push rbx', 'pop rbx']))
        elif k == 10: out.append('xorps xmm0, xmm0'); out.append(f'movups xmmword ptr [rbp - {x:#x}], xmm0')
        elif k == 11: out.append(f'movups xmmword ptr [rbp - {x:#x}], xmm1')
        elif k == 12: out.append(f'mov edi, dword ptr [{r} + 8]')
        else: out.append(f'lea rsi, [rbp - {x:#x}]')
    if rng.random() < 0.7: out.append(f'lea rsi, [rbp - {X:#x}]')
    return out
rng = random.Random(int(sys.argv[1])); N = int(sys.argv[2])
tmp = pathlib.Path(tempfile.mkdtemp()); diff = same = 0; outcomes = {}
for n in range(N):
    which = 'gp' if n % 2 == 0 else 'sdp'
    pre = asm(rnd_fn(rng, which))
    if pre is None: continue
    code = T.gp_code(pre) if which == 'gp' else T.prep(pre)
    g = T.game(tmp / f'g{n}', T.mkspec([T.GP if which == 'gp' else T.PREP], {0x100: code}))
    eb = g / 'eboot.bin'
    rows = (gamepresets if which == 'gp' else savedata_prepare).sites(Binary.load(eb), 0x400000)
    py = ''.join('%s %x %x %d %d\n' % (r['status'], r['call'], r.get('va', 0), r.get('len', 0), r.get('imm', 0) if which == 'sdp' else 0) for r in rows)
    c = subprocess.run(['/tmp/ufs/mkffpkg', '--bp-rules', str(eb), which, '400000'], capture_output=True, text=True).stdout
    for r in rows: outcomes[(which, r['status'])] = outcomes.get((which, r['status']), 0) + 1
    if py == c: same += 1
    else:
        diff += 1
        if diff <= 3: print('DIFF', which, '\n  asm:', '; '.join(rnd_fn(random.Random(0), which)[:0]), '\n  py:', py.strip(), '\n  c :', c.strip())
print(f'fuzz seed {sys.argv[1]}: {same} identical, {diff} different; outcomes {dict(sorted(outcomes.items()))}')
