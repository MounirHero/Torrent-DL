# v9.03 (a): Settings > System > App info - correct credits (user).
#  Every project named was checked in the sources: emulator cores (Genesis Plus GX, ClownMDEmu, SMS Plus, Gambatte, fixGB,
#  FCEUmm, PCSX-ReARMed, ProSystem, libretro-common), prebuilt libraries (whisper.cpp/ggml, eSpeak NG, Chromaprint,
#  rcheevos, moonlight-common-c, libvncclient), network (Mbed TLS, libsmb2, libnfs, libssh2, libdht - the torrent engine
#  is PS Play's own: the old "libtorrent" credit was wrong), cJSON, zlib, stb, NanoJPEG, Lua 5.4, FFmpeg, Ladybird LibJS,
#  THIRD_PARTY_NOTICES (ps5-opengl, Mesa, OpenGNM PSBC, the PS5 Payload SDK, fonts). Special thanks: stuey-81 and
#  sword.pdf. Support: ko-fi.com/insidematrixdev. The lines are built at draw time with T() (EN/IT), the old array was
#  fixed Italian text; "PS Play 3.0" -> "PS Play".
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
s = load('src/concepts/psplay.cpp')
a = s.index('        static const CreditLine kCredits[] = {\n            {"PS Play 3.0", 0},')
b = s.index('        constexpr float area_top = 250.0f, area_h = 740.0f, step = 64.0f;', a)
D = '\\xC2\\xB7'  # middle dot
new = r'''        // v9.03: checked against the sources; built each frame so the language is the current one
        const std::vector<CreditLine> kCredits = {
            {"PS Play", 0},
            {"Native GL Edition \xC2\xB7 PSPL47000", 3},
            {"", 3},
            {T("CREATED AND DEVELOPED BY", "IDEATO E SVILUPPATO DA"), 1},
            {"InsideMatrixDev", 2},
            {"MounirHero", 2},
            {"", 3},
            {T("SPECIAL THANKS", "RINGRAZIAMENTI SPECIALI"), 1},
            {"stuey-81", 2},
            {"sword.pdf", 2},
            {"", 3},
            {T("SUPPORT PS PLAY", "SOSTIENI PS PLAY"), 1},
            {"ko-fi.com/insidematrixdev", 2},
            {"", 3},
            {T("FOUNDATION", "BASE"), 1},
            {"BlackBearReloaded \xC2\xB7 ps5-homebrew-ui, ps5-opengl", 2},
            {"Mesa \xC2\xB7 OpenGNM PSBC", 2},
            {"PS5 Payload SDK \xC2\xB7 John T\xC3\xB6rnblom, ps5-payload-dev", 2},
            {"etaHEN \xC2\xB7 LightningMods", 2},
            {"PacBrew \xC2\xB7 PS5 packages", 2},
            {"", 3},
            {T("EMULATORS", "EMULATORI"), 1},
            {"Genesis Plus GX \xC2\xB7 Charles MacDonald, Eke-Eke", 2},
            {"ClownMDEmu \xC2\xB7 Clownacy", 2},
            {"SMS Plus \xC2\xB7 Charles MacDonald", 2},
            {"Gambatte \xC2\xB7 sinamas", 2},
            {"fixGB \xC2\xB7 FIX94", 2},
            {"FCEUmm \xC2\xB7 FCE Ultra team, NewRisingSun", 2},
            {"PCSX-ReARMed \xC2\xB7 notaz", 2},
            {"ProSystem \xC2\xB7 Greg Stanton", 2},
            {"libretro \xC2\xB7 RetroArch team", 2},
            {"PS5SX2 \xC2\xB7 sword.pdf", 2},
            {"rcheevos \xC2\xB7 RetroAchievements", 2},
            {"", 3},
            {T("MEDIA AND NETWORK", "MEDIA E RETE"), 1},
            {"FFmpeg", 2},
            {"Mbed TLS", 2},
            {"libsmb2, libnfs \xC2\xB7 Ronnie Sahlberg", 2},
            {"libssh2", 2},
            {"libdht \xC2\xB7 Juliusz Chroboczek", 2},
            {"moonlight-common-c \xC2\xB7 Moonlight", 2},
            {"LibVNCServer (libvncclient)", 2},
            {"cJSON \xC2\xB7 Dave Gamble", 2},
            {"zlib \xC2\xB7 Jean-loup Gailly, Mark Adler", 2},
            {"stb \xC2\xB7 Sean Barrett", 2},
            {"NanoJPEG \xC2\xB7 Martin J. Fiedler", 2},
            {"", 3},
            {T("VOICE, TEXT AND SCRIPTS", "VOCE, TESTO E SCRIPT"), 1},
            {"whisper.cpp, ggml \xC2\xB7 Georgi Gerganov", 2},
            {T("Whisper models \xC2\xB7 OpenAI", "Modelli Whisper \xC2\xB7 OpenAI"), 3},
            {"eSpeak NG", 2},
            {"Chromaprint \xC2\xB7 AcoustID", 2},
            {"Lua 5.4 \xC2\xB7 PUC-Rio", 2},
            {"Ladybird LibJS \xC2\xB7 Ladybird Browser", 2},
            {"", 3},
            {T("CONTENT AND SERVICES", "CONTENUTI E SERVIZI"), 1},
            {"Homebrew Hub \xC2\xB7 gbdev, gbadev, nesdev", 2},
            {T("NexGen99 \xC2\xB7 payload catalog", "NexGen99 \xC2\xB7 catalogo dei payload"), 2},
            {"Stremio \xC2\xB7 Cinemeta, OpenSubtitles", 2},
            {"SponsorBlock \xC2\xB7 Piped", 2},
            {"", 3},
            {"FONTS", 1},
            {"Inter \xC2\xB7 Montserrat \xC2\xB7 DejaVu \xC2\xB7 Bebas Neue", 2},
            {"Press Start 2P \xC2\xB7 Patrick Hand", 2},
            {"", 3},
            {"COMMUNITY", 1},
            {T("The PS5 homebrew community", "La comunita' homebrew PS5"), 2},
            {T("Everyone who tests and uses PS Play", "Chi prova e usa PS Play"), 2},
            {"", 3},
            {T("PS Play is GPL-3.0-or-later \xC2\xB7 every project keeps its own license",
               "PS Play e' GPL-3.0-or-later \xC2\xB7 ogni progetto mantiene la propria licenza"), 3},
            {"", 3},
            {"", 3},
            {T("Thank you for choosing PS Play", "Grazie per aver scelto PS Play"), 2},
        };
'''
s = s[:a] + new + s[b:]
old = '        const int n = static_cast<int>(sizeof(kCredits) / sizeof(kCredits[0]));'
assert s.count(old) == 1
s = s.replace(old, '        const int n = static_cast<int>(kCredits.size()); // v9.03')
old2 = '            const CreditLine &cl = kCredits[i];'
assert s.count(old2) == 1
s = s.replace(old2, '            const CreditLine &cl = kCredits[static_cast<std::size_t>(i)];')
save('src/concepts/psplay.cpp', s)
print('patch_v903_a_credits: ok')
