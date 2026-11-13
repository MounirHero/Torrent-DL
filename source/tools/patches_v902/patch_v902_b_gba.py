# v9.02 (b): more sources for emulator games - Game Boy Advance from Homebrew Hub.
#  Homebrew Hub publishes three open homebrew databases: Game Boy (GB/GBC), Game Boy Advance and NES. The Homebrew Store
#  used GB, GBC and NES; PS Play also emulates the GBA. GBA is now the 7th console (L1/R1): Homebrew Hub entries with
#  platform GBA, .gba ROMs, installed in roms/gba; opened from the GBA emulator the store starts on it. User catalogs
#  (v8.92) can add GBA entries too.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
h = load('src/psplay/hhub.hpp')
h = rep(h, '''                       : pl == "sms" ? has_ext(fn, {".sms"}) : pl == "gg" ? has_ext(fn, {".gg"}) : has_ext(fn, {".gb", ".gbc", ".cgb"});''',
           '''                       : pl == "sms" ? has_ext(fn, {".sms"}) : pl == "gg" ? has_ext(fn, {".gg"}) : pl == "gba" ? has_ext(fn, {".gba"}) // v9.02
                       : has_ext(fn, {".gb", ".gbc", ".cgb"});''')
h = rep(h, '''    const std::string sys = pl == "nes" ? "nes" : pl == "md" ? "md" : pl == "sms" ? "sms" : pl == "gg" ? "gg" : "gb";''',
           '''    const std::string sys = pl == "nes" ? "nes" : pl == "md" ? "md" : pl == "sms" ? "sms" : pl == "gg" ? "gg" : pl == "gba" ? "gba" : "gb"; // v9.02''')
h = rep(h, '''            const bool hub = lower(plat) == "gb" || lower(plat) == "gbc" || lower(plat) == "nes"; // v8.92: Homebrew Hub has these''',
           '''            const bool hub = lower(plat) == "gb" || lower(plat) == "gbc" || lower(plat) == "nes" || lower(plat) == "gba"; // v8.92 (v9.02: + GBA)''')
save('src/psplay/hhub.hpp', h)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    static const char *hh_plat_name(int p) { return p == 0 ? "GB" : p == 1 ? "GBC" : p == 2 ? "NES" : p == 3 ? "MD" : p == 4 ? "SMS" : "GG"; } // v8.92: + MD, SMS, GG''',
           '''    static const char *hh_plat_name(int p) { return p == 0 ? "GB" : p == 1 ? "GBC" : p == 2 ? "NES" : p == 3 ? "MD" : p == 4 ? "SMS" : p == 5 ? "GG" : "GBA"; } // v8.92: + MD, SMS, GG; v9.02: + GBA''')
s = rep(s, '''            hh_open((hh_plat_ + (input.is_pressed(Action::page_next) ? 1 : 5)) % 6); // v8.92: six consoles''',
           '''            hh_open((hh_plat_ + (input.is_pressed(Action::page_next) ? 1 : 6)) % 7); // v8.92: six consoles; v9.02: seven (GBA)''')
s = rep(s, '''        if (nm.find("Game Gear") != std::string::npos) return 5;''', '''        if (nm.find("Game Gear") != std::string::npos) return 5;
        if (nm.find("GBA") != std::string::npos || nm.find("Advance") != std::string::npos) return 6; // v9.02''')
save('src/concepts/psplay.cpp', s)
print('patch_v902_b_gba: ok')
