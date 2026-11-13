// v8.84: Gambatte glue - Game Boy and Game Boy Color (libgambatte, C++, its own GB class API; no libretro layer).
// Same contract as the other glues: picture -> g_emu_screen (integer scale, centred), audio 2097152 Hz -> 48 kHz ring
// read by emu_gbt_audio_pull(), buttons from emu_get_input_state() (libretro joypad ids).
// Battery saves: /data/ps_play/saves/<rom>.sav - the folder and name fixGB used, so saves carry over (games without a
// clock); clock games add <rom>.rtc. Written once a minute and when the game closes. Save states work (fixGB had none).
#include "gambatte.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
extern "C" {
#include "emu_core.h"
void pp_log_write(const char *, const char *, const char *, ...);
}
namespace
{
gambatte::GB *g_gb = nullptr;
gambatte::uint_least32_t g_vbuf[160 * 144];
gambatte::uint_least32_t g_abuf[2064 * 2 + 64];
unsigned g_frames = 0;
struct PadInput : gambatte::InputGetter
{
    unsigned operator()() override
    {
        auto on = [](unsigned id) { return emu_get_input_state(0, 0, 0, id) != 0; };
        unsigned m = 0;
        if (on(8)) m |= A;      // RETRO_DEVICE_ID_JOYPAD_A
        if (on(0)) m |= B;      // B
        if (on(2)) m |= SELECT; // SELECT
        if (on(3)) m |= START;  // START
        if (on(7)) m |= RIGHT;
        if (on(6)) m |= LEFT;
        if (on(4)) m |= UP;
        if (on(5)) m |= DOWN;
        return m;
    }
} g_input;
// audio: average the 2097152 Hz stream down to 48000 Hz
const unsigned kRing = 8192;
int16_t g_ring[kRing * 2];
unsigned g_rw = 0, g_rr = 0, g_fill = 0;
unsigned long long g_phase = 0;
int g_al = 0, g_ar = 0, g_n = 0;
int16_t g_ll = 0, g_lr = 0;
void push(int16_t l, int16_t r)
{
    g_ring[g_rw * 2] = l;
    g_ring[g_rw * 2 + 1] = r;
    g_rw = (g_rw + 1) % kRing;
    if (g_fill < kRing) ++g_fill;
    else g_rr = (g_rr + 1) % kRing;
}
void audio_in(const gambatte::uint_least32_t *s, std::size_t n)
{
    const int16_t *p = reinterpret_cast<const int16_t *>(s); // each sample: left then right, 16 bit
    for (std::size_t i = 0; i < n; ++i)
    {
        g_al += p[i * 2];
        g_ar += p[i * 2 + 1];
        ++g_n;
        g_phase += 48000;
        if (g_phase >= 2097152)
        {
            g_phase -= 2097152;
            if (g_n) { g_ll = static_cast<int16_t>(g_al / g_n); g_lr = static_cast<int16_t>(g_ar / g_n); g_al = g_ar = g_n = 0; }
            push(g_ll, g_lr);
        }
    }
}
void blit()
{
    const int scale = 1080 / 144 < 1920 / 160 ? 1080 / 144 : 1920 / 160; // 7
    const int dw = 160 * scale, dh = 144 * scale, ox = (1920 - dw) / 2, oy = (1080 - dh) / 2;
    if (g_emu_fb_w != 160 || g_emu_fb_h != 144) std::memset(g_emu_screen, 0, 1920 * 1080 * 4);
    g_emu_fb_w = 160;
    g_emu_fb_h = 144;
    for (int y = 0; y < 144; ++y)
    {
        uint32_t *d = g_emu_screen + static_cast<std::size_t>(oy + y * scale) * 1920 + ox;
        for (int x = 0; x < 160; ++x)
        {
            const uint32_t c = g_vbuf[y * 160 + x]; // 0x00RRGGBB
            const uint32_t px = 0xFF000000u | ((c & 0xFFu) << 16) | (c & 0xFF00u) | ((c >> 16) & 0xFFu);
            for (int sx = 0; sx < scale; ++sx) d[x * scale + sx] = px;
        }
        for (int sy = 1; sy < scale; ++sy) std::memcpy(d + static_cast<std::size_t>(sy) * 1920, d, static_cast<std::size_t>(dw) * 4);
    }
    (void)dh;
}
} // namespace

extern "C" int gbt_glue_init(void)
{
    g_rw = g_rr = g_fill = 0;
    g_phase = 0;
    g_al = g_ar = g_n = 0;
    return 0;
}
extern "C" int gbt_load_rom(const char *path)
{
    if (!path) return 0;
    delete g_gb;
    g_gb = new gambatte::GB;
    g_gb->setInputGetter(&g_input);
    ::mkdir("/data/ps_play/saves", 0777);
    g_gb->setSaveDir("/data/ps_play/saves/");
    const gambatte::LoadRes r = g_gb->load(path, gambatte::GB::MULTICART_COMPAT);
    if (r != gambatte::LOADRES_OK)
    {
        pp_log_write("emulatori", __func__, "Gambatte: ROM non caricata (%d): %s", static_cast<int>(r), path);
        delete g_gb;
        g_gb = nullptr;
        return 0;
    }
    g_frames = 0;
    pp_log_write("emulatori", __func__, "Gambatte: %s caricato (%s)", path, g_gb->isCgb() ? "Game Boy Color" : "Game Boy");
    return 1;
}
extern "C" int gbt_is_loaded(void) { return g_gb ? 1 : 0; }
extern "C" void gbt_run_frame(void)
{
    if (!g_gb) return;
    for (int guard = 0; guard < 40; ++guard) // a video frame is 35112 samples = about 17 runs of 2064 (40: safety margin)
    {
        std::size_t samples = 2064;
        const std::ptrdiff_t fr = g_gb->runFor(g_vbuf, 160, g_abuf, samples);
        audio_in(g_abuf, samples);
        if (fr >= 0) { blit(); break; }
    }
    if (++g_frames % 3600 == 0) g_gb->saveSavedata(); // about once a minute
}
extern "C" int emu_gbt_audio_pull(int16_t *dst, int max_frames)
{
    int n = 0;
    if (!dst || max_frames <= 0) return 0;
    while (g_fill > 0 && n < max_frames)
    {
        dst[n * 2] = g_ring[g_rr * 2];
        dst[n * 2 + 1] = g_ring[g_rr * 2 + 1];
        g_rr = (g_rr + 1) % kRing;
        --g_fill;
        ++n;
    }
    return n;
}
extern "C" int gbt_state_file(const char *path, int save)
{
    if (!g_gb || !path) return -1;
    return (save ? g_gb->saveState(g_vbuf, 160, std::string(path)) : g_gb->loadState(std::string(path))) ? 0 : -1;
}
extern "C" void gbt_glue_shutdown(void)
{
    if (g_gb) { g_gb->saveSavedata(); delete g_gb; g_gb = nullptr; }
}
