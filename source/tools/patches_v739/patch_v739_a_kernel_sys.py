# v7.39: crash del torrent all'avvio della sessione (salto all'indirizzo 0)
# Il rapporto di crash, letto con lo schema dei registri della PS5, mostra rip = 0: chiamata
# a un import non risolto. libtransmission chiama umask() subito dopo il passo "statistiche";
# l'SDK dichiara umask SOLO in libkernel_sys, che nel processo di un'app non c'e'.
# Era il crash del torrent da sempre (v7.24, v7.27, v7.38: sempre dopo "statistiche").
#  - src/runtime/kernel_sys_compat.c: le 14 funzioni dichiarate solo in libkernel_sys
#    (umask fork fchdir fchown lchown lchmod lchflags symlink linkat lutimes futimesat fstatat
#    unlinkat openat) definite nell'app con funzioni di libkernel o errore pulito
#  - rapporto di crash: riconosce lo schema dei registri PS5 (rip/cs/rflags/rsp/ss agli indici
#    26-30 del contesto, 6 posizioni dopo FreeBSD) -> rip, rsp e scansione dello stack giusti
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

shutil.copyfile(os.path.join(HERE, 'kernel_sys_compat.c'), os.path.join(ROOT, 'src/runtime/kernel_sys_compat.c'))
p = 'src/psplay/plog.cpp'
s = load(p)
s = rep(s, '''        for (int i = 0; i < 16; ++i)
            regs[i] = v[i];
#endif
    }''', '''        for (int i = 0; i < 16; ++i)
            regs[i] = v[i];
        // v7.39: sulla PS5 rip/cs/rflags/rsp/ss stanno 6 posizioni dopo lo schema FreeBSD
        // (indici 26-30 del contesto): li riconosco dai selettori di segmento (cs, ss piccoli)
        {
            const auto *q = reinterpret_cast<const std::uint64_t *>(&uc->uc_mcontext);
            if (q[27] != 0 && q[27] < 0x100 && q[30] != 0 && q[30] < 0x100 && (q[28] & 0x2) != 0)
            {
                rip = q[26];
                rsp = q[29];
                regs[15] = rsp;
                g_ps5_layout = true;
            }
        }
#endif
    }''')
s = rep(s, '''    w.s("rip: ");
    w.hex(rip);''', '''    w.s(g_ps5_layout ? "registri: schema PS5 (rip/rsp agli indici 26/29)\\n" : "registri: schema FreeBSD\\n");
    w.s("rip: ");
    w.hex(rip);''')
s = rep(s, '''volatile sig_atomic_t g_in_crash = 0;''', '''volatile sig_atomic_t g_in_crash = 0;
bool g_ps5_layout = false; // v7.39''')
save(p, s)
print('patch_v739_a_kernel_sys: ok')
