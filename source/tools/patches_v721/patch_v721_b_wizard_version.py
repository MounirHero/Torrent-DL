# v7.21: il quick setup si apriva a ogni avvio (log v7.19: "home -> wizard (primo avvio)" in
# ogni sessione): setup_done.txt si scriveva solo completandolo. Ora la prima apertura
# automatica lo segna come visto; resta disponibile da Impostazioni > Ripeti quick setup.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/concepts/psplay.cpp')
s = io.open(p, encoding='utf-8').read()
old = '''        if (boot_wizard_)
        {
            boot_wizard_ = false;
            page_ = Page::wizard;
            wizard_step_ = 0;
        }'''
new = '''        if (boot_wizard_)
        {
            boot_wizard_ = false;
            page_ = Page::wizard;
            wizard_step_ = 0;
            // v7.21: una sola apertura automatica, anche se si esce con Indietro
            if (FILE *f = std::fopen(psplay::dp("/data/ps_play/setup_done.txt"), "wb"))
            {
                std::fputs("1\\n", f);
                std::fclose(f);
            }
        }'''
assert s.count(old) == 1
s = s.replace(old, new)
for a, b in [('psplay::log::init("PS Play Native GL v7.20");', 'psplay::log::init("PS Play Native GL v7.21");'),
             ('"PS Play Native GL v7.20 avviato, root="', '"PS Play Native GL v7.21 avviato, root="')]:
    assert s.count(a) == 1
    s = s.replace(a, b)
io.open(p, 'w', encoding='utf-8').write(s)
V = os.path.join(ROOT, 'sce_sys/param.json')
v = io.open(V).read()
assert v.count('"contentVersion": "01.007.020"') == 1
io.open(V, 'w').write(v.replace('"contentVersion": "01.007.020"', '"contentVersion": "01.007.021"'))
print('patch_v721_b_wizard_version: ok')
