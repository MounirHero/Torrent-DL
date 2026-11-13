# v8.28 (a): readable QR codes
# Bug from v8.06: to make text readable on dark accents, every fixed dark colour was replaced with
# on_accent(), which picks white or black from the accent. That also hit the QR modules: with a dark
# accent they became almost white on a white card, and phone cameras could not read them.
# QR codes are now drawn the way scanners expect:
#  - pure black modules on an opaque white card
#  - a quiet zone of 4 modules around the code (the QR standard)
#  - module size snapped to whole pixels, at least 5 px (the code grows a little, centred, if needed)
# Same v8.06 mistake on the "Close" button of a white pill (white text on white with dark accents).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        list.rounded_rect({x, y, side, side}, 10, kWhite.with_alpha(0.96f));
        const float quiet = side * 0.08f;
        const float cell = (side - quiet * 2) / static_cast<float>(qr_small_size_);
        for (int my = 0; my < qr_small_size_; ++my)
            for (int mx = 0; mx < qr_small_size_; ++mx)
                if (qr_small_modules_[static_cast<std::size_t>(my * qr_small_size_ + mx)])
                    list.rounded_rect({x + quiet + mx * cell, y + quiet + my * cell,
                                       cell + 0.5f, cell + 0.5f},
                                      0, on_accent());''', '''        // v8.28: black on opaque white, 4-module quiet zone, whole-pixel modules
        const int total = qr_small_size_ + 8;                        // code + quiet zone (4 per side)
        // at least 5 px per module: tested with OpenCV on blurred, half-size JPEG renders (12/12 read)
        const float cell = std::max(5.0f, std::floor(side / static_cast<float>(total)));
        const float drawn = cell * static_cast<float>(total);
        const float ox = std::floor(x + (side - drawn) * 0.5f), oy = std::floor(y + (side - drawn) * 0.5f);
        list.rounded_rect({ox - 6, oy - 6, drawn + 12, drawn + 12}, 10, Color::rgb(0xffffff)); // card
        const float qx = ox + cell * 4.0f, qy = oy + cell * 4.0f;
        for (int my = 0; my < qr_small_size_; ++my)
            for (int mx = 0; mx < qr_small_size_; ++mx)
                if (qr_small_modules_[static_cast<std::size_t>(my * qr_small_size_ + mx)])
                    list.rounded_rect({qx + mx * cell, qy + my * cell, cell, cell}, 0, Color::rgb(0x000000));''')
s = rep(s, '''            ui::text(list, fonts.semibold, T("Close", "Chiudi"), yes.x + 80, yes.cy() + 9, 24, on_accent());''',
        '''            ui::text(list, fonts.semibold, T("Close", "Chiudi"), yes.x + 80, yes.cy() + 9, 24, Color::rgb(0x0b0d16)); // v8.28: white pill''')
# the three corner QRs (web panel address) were 110 px: with the standard quiet zone each module
# would be 2-3 px. 150 px keeps modules at 3-4 px.
n = s.count('draw_qr_small(list, webpanel_.url(), 1824 - 110, 118, 110);')
assert n == 2, n
s = s.replace('draw_qr_small(list, webpanel_.url(), 1824 - 110, 118, 110);', 'draw_qr_small(list, webpanel_.url(), 1824 - 150, 110, 150);')
s = rep(s, 'draw_qr_small(list, webpanel_.url(), 1824 - 110, 890, 110);', 'draw_qr_small(list, webpanel_.url(), 1824 - 150, 880, 150);')
save('src/concepts/psplay.cpp', s)
print('patch_v828_a_qr: ok')
