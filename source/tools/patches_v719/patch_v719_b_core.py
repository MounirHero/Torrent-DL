# v7.19: correzioni dai log/segnalazioni della console (v7.18)
#  1. MUSICA E VIDEO MUTI: il player musicale del kit imposta il volume dello slot 1 del mixer
#     a 0 (music.cpp: set_stream_gain(1, 0)) e non lo rialza mai; il motore di PS Play suona
#     sullo slot 1. Ora ogni aggancio al motore (e il player del kit) porta lo slot 1 a 1.
#  2. tile dei giochi: l'icona riempie tutto il tile (ritaglio centrato, senza bordi neri)
#  3. emulatori: ricerca ricorsiva per estensione anche in <root>/roms e /mnt/usb0/roms
#  4. file manager: le USB non collegate non compaiono (punto di mount vuoto = assente)
#  5. DLNA: la console non trova piu' se stessa nella scansione
#  6. image_decode: il buffer da 64 KB per riconoscere i JPEG progressivi era sullo stack
#     (le miniature ora si decodificano sui thread della CoverCache): ora sull'heap
#  7. banner del kit "L1 01/01 PS Play R1" all'avvio: solo se ci sono piu' app nel kit
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel):
    return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s):
    io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:70], s.count(old))
    return s.replace(old, new)

# ---- 1. volume dello slot 1
s = load('src/concepts/psplay.cpp')
pat = re.compile(r'(?P<ind>[ \t]*)if \((?P<pre>context_\.mixer && )?!context_\.mixer->swap_stream\(1, &video_\.ring_\)\)\n'
                 r'[ \t]*context_\.mixer->attach_stream\(1, &video_\.ring_\);\n')
def gain(m):
    ind = m.group('ind')
    guard = 'if (context_.mixer)\n' + ind + '    ' if m.group('pre') else ''
    return m.group(0) + ind + guard + 'context_.mixer->set_stream_gain(1, 1.0f, 0.05f); // v7.19: slot 1 udibile\n'
s, n = pat.subn(gain, s)
assert n >= 6, n
print('agganci al motore con volume:', n)

# ---- 2. icona del gioco a tutto tile
s = rep(s, '''            if (icon)
                list.image(icon, {r.cx() - isz / 2, r.cy() - isz / 2 - 6, isz, isz},
                           gfx::kFullUv, kWhite, 12.0f);''', '''            if (icon)
            {
                // v7.19: l'icona riempie il tile (ritaglio centrato, niente bordi neri)
                const float ar = r.w / std::max(1.0f, r.h);
                const gfx::Rect uv = ar >= 1.0f ? gfx::Rect{0.0f, (1.0f - 1.0f / ar) * 0.5f, 1.0f, 1.0f / ar}
                                                : gfx::Rect{(1.0f - ar) * 0.5f, 0.0f, ar, 1.0f};
                list.image(icon, r, uv, kWhite, radius);
            }''')

# ---- 3. ROM: ricerca generale ricorsiva
s = rep(s, '''        for (const auto &it : found)
            emu_roms_.push_back({it.second.substr(it.second.rfind('/') + 1), it.second});
        std::sort(emu_roms_.begin(), emu_roms_.end());''', '''        // v7.19: ricerca generale per estensione in <root>/roms e /mnt/usb0/roms (sottocartelle
        // comprese): non serve piu' rispettare i nomi delle cartelle di sistema
        for (const std::string &root : {psplay::data_root() + "/roms", std::string("/mnt/usb0/roms")})
        {
            const char *r = root.c_str();
            if (sysdir == "ps2") scan_media_into(r, {"iso", "chd", "cso", "zso"}, found, 5);
            else if (sysdir == "psx") scan_media_into(r, {"cue", "chd", "pbp"}, found, 5);
            else if (sysdir == "nes") scan_media_into(r, {"nes", "fds", "unf", "unif"}, found, 5);
            else if (sysdir == "gb") scan_media_into(r, {"gb", "gbc", "gbs"}, found, 5);
            else if (sysdir == "md") scan_media_into(r, {"md", "gen", "smd"}, found, 5); // .bin escluso
            else if (sysdir == "sms") scan_media_into(r, {"sms"}, found, 5);
            else if (sysdir == "gg") scan_media_into(r, {"gg"}, found, 5);
            else if (sysdir == "a7800") scan_media_into(r, {"a78"}, found, 5);
        }
        std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
        found.erase(std::unique(found.begin(), found.end(),
                                [](const auto &a, const auto &b) { return a.second == b.second; }),
                    found.end());
        for (const auto &it : found)
            emu_roms_.push_back({it.second.substr(it.second.rfind('/') + 1), it.second});
        std::sort(emu_roms_.begin(), emu_roms_.end());''')

# ---- 4. USB non collegate nascoste
s = rep(s, '''                const bool special = root[1][0] == '@';
                DIR *probe = special ? nullptr : ::opendir(root[1]);
                if (special || probe)
                {''', '''                const bool special = root[1][0] == '@';
                DIR *probe = special ? nullptr : ::opendir(root[1]);
                // v7.19: /mnt/usbN esiste anche senza chiavetta: vuota = non collegata
                if (probe && std::strncmp(root[1], "/mnt/usb", 8) == 0)
                {
                    bool any = false;
                    while (dirent *de = ::readdir(probe))
                        if (de->d_name[0] != '.')
                        {
                            any = true;
                            break;
                        }
                    if (!any)
                    {
                        ::closedir(probe);
                        probe = nullptr;
                    }
                }
                if (special || probe)
                {''')

# ---- 5. DLNA: niente console stessa
s = rep(s, '''                    bool dup = false;
                    for (const std::string &d : dlna_pending_)
                        if (d == where)
                            dup = true;''', '''                    bool dup = false;
                    // v7.19: la console non deve trovare se stessa
                    const std::string me = psplay::WebPanel::local_ip();
                    if (!me.empty() && where.find("//" + me + ":") != std::string::npos)
                        dup = true;
                    for (const std::string &d : dlna_pending_)
                        if (d == where)
                            dup = true;''')
save('src/concepts/psplay.cpp', s)

# ---- 1b. player musicale del kit
m = load('src/audio/music.cpp')
m = rep(m, '''    mixer_ = &mixer;
    if (!mixer.swap_stream(1, &ring_))
        mixer.attach_stream(1, &ring_);
    return true;''', '''    mixer_ = &mixer;
    if (!mixer.swap_stream(1, &ring_))
        mixer.attach_stream(1, &ring_);
    mixer.set_stream_gain(1, 1.0f, 0.05f); // v7.19: lo slot 1 partiva e restava a volume 0
    return true;''', n=2)
save('src/audio/music.cpp', m)

# ---- 6. buffer JPEG sull'heap
im = load('src/psplay/image.hpp')
im = rep(im, '''            unsigned char head[65536];
            const std::size_t rn = std::fread(head, 1, sizeof(head), jf);''', '''            // v7.19: 64 KB sull'heap (prima sullo stack, ora si decodifica anche nei thread)
            std::vector<unsigned char> head_buf(65536);
            unsigned char *head = head_buf.data();
            const std::size_t rn = std::fread(head, 1, head_buf.size(), jf);''')
save('src/psplay/image.hpp', im)

# ---- 7. banner del kit solo con piu' app
sh = load('src/app/shell.cpp')
sh = rep(sh, '''    const float banner = banner_show_.value;
    if (banner > 0.01f)''', '''    const float banner = banner_show_.value;
    if (banner > 0.01f && concepts_.size() > 1) // v7.19: con una sola app il banner non serve''')
save('src/app/shell.cpp', sh)
print('patch_v719_b_core: ok')
