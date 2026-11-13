# v7.35: Emulatori - scheda PS2 = "PS5SX2 Installer" con l'icona di PS5SX2
#  - icona: sce_sys/icon0.png del pacchetto PS5SX2 -> assets/icons/ps5sx2.jpg (+ variante mono),
#    incorporata nell'eseguibile (gen_embedded_assets.py)
#  - la scheda mostra "PS5SX2 Installer", l'icona e lo stato (installato / Croce per installare)
#    invece di "PS2", numero di ROM, BIOS e roms/ps2; la logica di installazione non cambia
import io, os, subprocess, sys
from PIL import Image
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

im = Image.open(os.path.join(HERE, 'icons_src/ps5sx2.png')).convert('RGB').resize((256, 256), Image.LANCZOS)
im.save(os.path.join(ROOT, 'assets/icons/ps5sx2.jpg'), 'JPEG', quality=90, optimize=True)
g = im.convert('L')
os.makedirs(os.path.join(ROOT, 'assets/icons/mono'), exist_ok=True)
g.convert('RGB').save(os.path.join(ROOT, 'assets/icons/mono/ps5sx2.jpg'), 'JPEG', quality=90, optimize=True)
subprocess.check_call([sys.executable, os.path.join(ROOT, 'tools/gen_embedded_assets.py'), ROOT])

s = load('src/concepts/psplay.cpp')
s = rep(s, '''            ui::text(list, fonts.display, e.name.c_str(), r.x + 30, r.y + 70, 46, kWhite);
            char roms[64];''', '''            if (e.name == "PS2") // v7.35: scheda PS5SX2 Installer con la sua icona
            {
                if (const std::uint32_t ic = psplay::load_texture("/app0/assets/icons/ps5sx2.jpg"))
                    list.image(ic, {r.x + r.w - 190, r.y + 30, 160, 160}, gfx::kFullUv, kWhite, 18.0f);
                ui::text(list, fonts.display, "PS5SX2", r.x + 30, r.y + 70, 46, kWhite);
                ui::text(list, fonts.semibold, "Installer", r.x + 30, r.y + 106, 26, e.accent.with_alpha(0.95f));
                const bool inst = ::access("/data/homebrew/PPSA99203/eboot.bin", F_OK) == 0;
                ui::paragraph(list, fonts.regular,
                              inst ? T("Installed: start it from the PS5 home screen", "Installato: avvialo dalla home della PS5")
                                   : T("Cross: install the PS2 emulator (PS5SX2)", "Croce: installa l'emulatore PS2 (PS5SX2)"),
                              r.x + 30, r.y + 146, 18, r.w - 250, 24,
                              inst ? Color::rgb(0x58d68d) : kWhite.with_alpha(0.8f), 2);
                continue;
            }
            ui::text(list, fonts.display, e.name.c_str(), r.x + 30, r.y + 70, 46, kWhite);
            char roms[64];''')
save('src/concepts/psplay.cpp', s)
print('patch_v735_b_ps5sx2: ok')
