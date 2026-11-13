# v8.29 (d): coloured category titles in the Payload Hub
# List section titles were always drawn in a muted grey. A title can now carry a colour (the
# ListItem swatch, unused for titles until now): it is drawn in that colour and a bit larger.
# The Payload Hub gives every category title its own colour, taken from its name, so the same
# category always has the same colour.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
l = load('src/ui/components/list.cpp')
l = rep(l, '''        if (item.header)
        {
            paint.label(upper(item.title), row.x + style.padding, row.y + row.h - 14.0f,
                        style.header_size,
                        style.panel || style.cards ? theme.text_muted : paint.page_text_muted());
        }''', '''        if (item.header)
        {
            if (item.swatch.a > 0.0f) // v8.29: coloured section title
                paint.label(upper(item.title), row.x + style.padding, row.y + row.h - 12.0f,
                            style.header_size * 1.25f, item.swatch);
            else
                paint.label(upper(item.title), row.x + style.padding, row.y + row.h - 14.0f,
                            style.header_size,
                            style.panel || style.cards ? theme.text_muted : paint.page_text_muted());
        }''')
save('src/ui/components/list.cpp', l)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        auto header = [&](std::string t) {
            ui::ListItem it;
            it.title = std::move(t);
            it.header = true;
            v.push_back(std::move(it));
        };''', '''        auto header = [&](std::string t) {
            ui::ListItem it;
            // v8.29: each category title in its own colour (stable: taken from the name)
            static const std::uint32_t kHdrCol[] = {0x5dade2, 0xf5a623, 0x2ecc71, 0xe74c3c, 0xbb8fce,
                                                    0x1abc9c, 0xf1c40f, 0xff7f6e, 0x7fb3ff, 0xa3e635};
            std::uint32_t h = 2166136261u;
            for (char ch : t) { h ^= static_cast<unsigned char>(ch); h *= 16777619u; }
            it.swatch = Color::rgb(kHdrCol[h % 10]);
            it.title = std::move(t);
            it.header = true;
            v.push_back(std::move(it));
        };''')
save('src/concepts/psplay.cpp', s)
print('patch_v829_d_hub_headers: ok')
