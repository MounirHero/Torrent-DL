# v7.16: crash log leggibile sulla PS5. Il gestore leggeva i registri con la struttura
# mcontext di FreeBSD, ma sulla console i valori risultano sfasati (crash.log v7.15:
# rsp=0 su un thread vivo, rip=0x1bb, backtrace vuoto). Si aggiunge il dump grezzo dei
# primi 40 valori a 64 bit del contesto: dal prossimo crash si ricava l'ordine reale dei
# registri e si sistema la lettura (backtrace con simboli).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/psplay/plog.cpp')
s = io.open(p, encoding='utf-8').read()
old = '''    w.s("image base: ");
    w.hex(g_image_base);
    w.s("   text<: ");
    w.hex(g_text_end);
    w.nl();
'''
new = old + '''    // v7.16: contesto grezzo (ordine dei registri sulla PS5 da verificare)
    if (ucv)
    {
        const auto *q = reinterpret_cast<const std::uint64_t *>(&static_cast<ucontext_t *>(ucv)->uc_mcontext);
        w.s("mcontext grezzo:");
        for (int i = 0; i < 40; ++i)
        {
            w.s(i % 4 == 0 ? "\\n  " : " ");
            w.dec(static_cast<std::uint64_t>(i));
            w.s("=");
            w.hex(q[i]);
        }
        w.nl();
    }
'''
assert s.count(old) == 1
s = s.replace(old, new)
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v716_c_crash_dump: ok')
