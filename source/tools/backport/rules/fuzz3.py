import sys, random, subprocess, tempfile, pathlib, shutil
exec(open('/tmp/rv/fuzz.py').read().split('def rnd_fn')[0])
CALL_PLT = 'call .Lstart - 240'          # code sits at text 0x100, PLT0 at text 0x10
def build_struct(rng, X):
    out = []
    if rng.random() < 0.65:   # biased: a near-valid request (blocks + one -1 at +0x18, sometimes read-only mode)
        if rng.random() < 0.3: out += ['xorps xmm0, xmm0', f'movups xmmword ptr [rbp - {X - 0x10:#x}], xmm0']
        out.append(f'mov qword ptr [rbp - {X - 0x10:#x}], 0x100')
        out.append(f'mov qword ptr [rbp - {X - 0x18:#x}], {rng.choice([-1, -1, -1, 0])}')
        if rng.random() < 0.3: out.append(f'mov dword ptr [rbp - {X - 0x20:#x}], {rng.choice([1, 1, 0])}')
        if rng.random() < 0.6: return out
    for _ in range(rng.randint(0, 9)):
        k = rng.randrange(11)
        if k == 0: out.append(f'mov qword ptr [rbp - {X - 0x10:#x}], {rng.choice([0x100, 0x2000, 0]):#x}')     # blocks
        elif k in (1, 2): out.append(f'mov qword ptr [rbp - {X - 0x18:#x}], {rng.choice([-1, -1, 0, 5])}')    # +0x18
        elif k == 3: out.append(f'mov dword ptr [rbp - {X - 0x18:#x}], {rng.choice([-1, 0])}')
        elif k == 4: out.append(f'mov dword ptr [rbp - {X - 0x20:#x}], {rng.choice([1, 0, 2])}')              # mode
        elif k == 5: out += ['xorps xmm0, xmm0', f'movups xmmword ptr [rbp - {X - 0x10:#x}], xmm0']
        elif k == 6: out.append(f'mov qword ptr [rbp - {X - 0x10:#x}], rbx')
        elif k == 7: out.append(rng.choice(['mov rax, rbx', 'mov esi, 3', 'nop', 'mov rcx, rdx']))
        elif k == 8: out.append(f'mov qword ptr [rbp - {X:#x}], 0')
        else: out.append(f'mov qword ptr [rbp - {X - 0x28:#x}], -1')
    return out
def setup_rdi(rng, X):
    return rng.choice([[f'lea rdi, [rbp - {X:#x}]'], [f'lea rax, [rbp - {X:#x}]', 'mov rdi, rax'],
                       [f'lea rax, [rbp - {X + 8:#x}]', 'add rax, 8', 'mov rdi, rax'], ['mov rdi, rbx'],
                       [f'lea rsi, [rbp - {X:#x}]', 'mov rdi, rsi']])
def program(rng):
    X = rng.choice([0x40, 0x58, 0x80]); lines = ['.Lstart:']
    form = rng.randrange(3)
    if form == 0:   # direct: build + call in one function
        lines += ['push rbp', 'mov rbp, rsp', 'sub rsp, 0x90'] + build_struct(rng, X) + setup_rdi(rng, X) + [CALL_PLT, 'leave', 'ret', 'int3', 'int3']
    else:           # wrapper W(req) calls Mount3; callers build the request (form 2: two levels)
        w = ['.Lw:', 'push rbp', 'mov rbp, rsp']
        if rng.random() < 0.3: w.append(f'mov qword ptr [rdi + 0x18], {rng.choice([-1, 0])}')
        if rng.random() < 0.3: w += ['mov rax, rdi', 'mov rdi, rax']
        w += [CALL_PLT, 'pop rbp', 'ret', 'int3', 'int3']
        lines += w
        target = '.Lw'
        if form == 2:
            lines += ['.Lw2:', 'push rbp', 'mov rbp, rsp', 'call .Lw', 'pop rbp', 'ret', 'int3', 'int3']; target = '.Lw2'
        for c in range(rng.randint(1, 2)):
            lines += ['push rbp', 'mov rbp, rsp', 'sub rsp, 0x90'] + build_struct(rng, X) + setup_rdi(rng, X) + [f'call {target}', 'leave', 'ret', 'int3', 'int3']
    return lines
if __name__ == '__main__':
    rng = random.Random(int(sys.argv[1])); NC = int(sys.argv[2]); tmp = pathlib.Path(tempfile.mkdtemp()); same = diff = 0; kinds = {}
    for n in range(NC):
        code = asm(program(rng))
        if code is None: continue
        g = T.game(tmp / f'g{n}', T.mkspec([T.MOUNT3], {0x100: code}, size=0x100 + len(code) + 0x40))
        eb = str(g / 'eboot.bin')
        py = subprocess.run(['python3', '/tmp/rv/ref_sdm.py', eb, '400000'], capture_output=True, text=True).stdout
        c = subprocess.run(['/tmp/ufs/mkffpkg', '--bp-rules', eb, 'sdm', '400000'], capture_output=True, text=True).stdout
        for l in py.split('\n'):
            if l: kinds[l[0]] = kinds.get(l[0], 0) + 1
        if py == c: same += 1
        else:
            diff += 1
            if diff <= 3: print('DIFF\n py:', py.strip().replace('\n', ' | '), '\n c :', c.strip().replace('\n', ' | '))
    print(f'fuzz3 seed {sys.argv[1]}: {same} identical, {diff} different; findings {dict(sorted(kinds.items()))}')
