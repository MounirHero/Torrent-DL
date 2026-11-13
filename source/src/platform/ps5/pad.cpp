// ps5-homebrew-ui - DualSense input through scePad.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform/ps5/pad.hpp"

#include "platform/ps5/system.hpp"

#include <cstddef>
#include <cstdint>
#include <atomic>
#include <pthread.h>
#include <time.h>
#include <unistd.h>

namespace
{

// scePadRead sample layout (120 bytes), as typed in ProsperoLight.
struct RawPadSample
{
    std::uint32_t buttons;
    std::uint8_t left_x;
    std::uint8_t left_y;
    std::uint8_t right_x;
    std::uint8_t right_y;
    std::uint8_t l2;
    std::uint8_t r2;
    std::uint8_t reserved0[66];
    std::int32_t connected;
    std::uint64_t timestamp_us;
    std::uint8_t extension[16];
    std::uint8_t connected_count;
    std::uint8_t reserved1[15];
};
static_assert(sizeof(RawPadSample) == 120);
static_assert(offsetof(RawPadSample, connected) == 0x4c);
static_assert(offsetof(RawPadSample, timestamp_us) == 0x50);
static_assert(offsetof(RawPadSample, connected_count) == 0x68);
static_assert(offsetof(RawPadSample, reserved0) == 0x0A);
// v1.005: ScePadTouchData at 0x34 (layout from ProsperoWeb's ps5_touchpad.cpp / SDL's
// PS5_PadData): u8 count, u8[3], u32, then 2 x {u16 x, u16 y, u8 id, u8[3]}.
constexpr std::size_t kTouchDataOffset = 0x34 - 0x0A; // inside reserved0
// The DualSense pad reports 0..1919 x 0..1079; grown at run time if a touch goes past it.
static int g_touch_w = 1920, g_touch_h = 1080;

constexpr int kAlreadyInitialized = static_cast<int>(0x80960003);
// The classic two-motor rumble (the other mode is the DualSense's haptics).
constexpr int kVibrationModeCompatible = 2;

struct PadVibration
{
    std::uint8_t large_motor;
    std::uint8_t small_motor;
};

struct PadColor
{
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
    std::uint8_t reserved;
};

} // namespace

extern "C"
{
    int sceUserServiceInitialize(const void *params);
    int sceUserServiceTerminate(void);
    int sceUserServiceGetInitialUser(int *user);
    int scePadInit(void);
    int scePadOpen(int user, int type, int index, const void *parameters);
    int scePadRead(int handle, RawPadSample *samples, int count);
    int scePadClose(int handle);
    int scePadGetHandle(int user, int type, int index);                // v8.91
    void pp_log_write(const char *cat, const char *fn, const char *fmt, ...); // v8.91: the app's own logs
    int pp_user_id(const char **source); // v8.99: initial, foreground or logged-in user
    int scePadSetVibrationMode(int handle, int mode);
    int scePadSetVibration(int handle, const PadVibration *vibration);
    int scePadSetLightBar(int handle, const PadColor *color);
    int scePadSetTriggerEffect(int handle, const void *param); // v9.87: the DualSense's adaptive triggers
}

// ---- v9.87: the controller's settings (PS Play's Settings > General > Controller) ----
namespace
{
std::atomic<float> g_rumble_scale{1.0f};
std::atomic<int> g_light_override{-1};   // packed 0xRRGGBB set by PS Play, -1 = the shell's accent
std::atomic<int> g_trigger_mode{0};
std::atomic<int> g_trigger_applied{-1};
std::atomic<int> g_rumble_handle{-1};
std::atomic<long long> g_rumble_deadline_us{0}; // when the running vibration must stop (0 = none)

long long now_us()
{
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<long long>(ts.tv_sec) * 1000000LL + ts.tv_nsec / 1000;
}

// The vibration is stopped by this thread, not by the main loop: when the app is busy for seconds (the v9.86 logs: the
// main thread blocked up to 8 s) the motors no longer keep running until the next frame.
void *rumble_watch(void *)
{
    for (;;)
    {
        usleep(10000);
        const long long d = g_rumble_deadline_us.load();
        if (d != 0 && now_us() >= d)
        {
            g_rumble_deadline_us.store(0);
            const int h = g_rumble_handle.load();
            if (h >= 0)
            {
                const PadVibration stop{0, 0};
                scePadSetVibration(h, &stop);
            }
        }
    }
    return nullptr;
}

// ScePadTriggerEffectParam: a mask (L2 0x01, R2 0x02) and one 56-byte command per trigger
struct TriggerCommand
{
    std::int32_t mode; // 0 off, 1 feedback, 2 weapon, 3 vibration
    std::uint8_t pad[4];
    std::uint8_t data[48];
};
struct TriggerParam
{
    std::uint8_t mask;
    std::uint8_t pad[7];
    TriggerCommand command[2];
};
void apply_trigger(int handle, int mode)
{
    TriggerParam p{};
    p.mask = 0x03;
    for (int i = 0; i < 2; ++i)
    {
        TriggerCommand &c = p.command[i];
        switch (mode)
        {
        case 1: c.mode = 1; c.data[0] = 2; c.data[1] = 2; break;        // light resistance from 20 % of the travel
        case 2: c.mode = 1; c.data[0] = 2; c.data[1] = 5; break;        // medium
        case 3: c.mode = 1; c.data[0] = 2; c.data[1] = 8; break;        // strong
        case 4: c.mode = 2; c.data[0] = 2; c.data[1] = 6; c.data[2] = 7; break; // a click, as a trigger's
        case 5: c.mode = 3; c.data[0] = 2; c.data[1] = 3; c.data[2] = 30; break; // a light buzz
        default: c.mode = 0; break;
        }
    }
    const int r = scePadSetTriggerEffect(handle, &p);
    pp_log_write("input", "Pad::trigger", "scePadSetTriggerEffect mode %d -> 0x%08x", mode, static_cast<unsigned>(r));
}
} // namespace

extern "C" void hui_pad_set_rumble_scale(float scale) { g_rumble_scale.store(scale < 0.0f ? 0.0f : scale); }
extern "C" void hui_pad_set_trigger_mode(int mode) { g_trigger_mode.store(mode); }
extern "C" void hui_pad_set_light(int r, int g, int b)
{
    auto c = [](int v) { return v < 0 ? 0 : v > 255 ? 255 : v; };
    g_light_override.store((c(r) << 16) | (c(g) << 8) | c(b));
}

namespace hui::ps5
{

Pad::~Pad()
{
    close();
}

bool Pad::open()
{
    const int init = sceUserServiceInitialize(nullptr);
    owns_user_service_ = init == 0;
    if (init != 0 && init != kAlreadyInitialized)
        sys::log("[HUI] pad sceUserServiceInitialize=0x%08x", static_cast<unsigned>(init));
    const char *src = "none";
    user_ = pp_user_id(&src); // v8.99: a relaunched PS Play has no initial user
    pp_log_write("input", "Pad::open", "pad user 0x%08x (%s)", static_cast<unsigned>(user_), src);
    if (user_ == -1)
    {
        sys::log("[HUI] pad no user yet");
        return try_open_once(); // read() keeps retrying
    }
    const int pad_init = scePadInit();
    if (pad_init != 0)
        sys::log("[HUI] pad scePadInit=0x%08x", static_cast<unsigned>(pad_init));
    // The pad service can lag behind title start; retry briefly.
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        handle_ = scePadOpen(user_, 0, 0, nullptr);
        if (handle_ >= 0)
        {
            const int mode = scePadSetVibrationMode(handle_, kVibrationModeCompatible);
            g_trigger_applied.store(-1); light_bar_ = 0xFFFFFFFFu; // v9.87: a new handle - the triggers and the light again
            sys::log("[HUI] pad open user=0x%08x handle=%d attempts=%d vibration_mode=0x%x",
                     static_cast<unsigned>(user_), handle_, attempt + 1,
                     static_cast<unsigned>(mode));
            return true;
        }
        sys::sleep_us(50000);
    }
    sys::log("[HUI] pad scePadOpen failed=0x%08x", static_cast<unsigned>(handle_));
    pp_log_write("input", "Pad::open", "scePadOpen failed 0x%08x after 20 tries: retrying every second", static_cast<unsigned>(handle_));
    handle_ = -1;
    return try_open_once(); // v8.91: one more way in (scePadGetHandle); read() keeps retrying
}

// v8.91: one non-blocking attempt - the user again, scePadOpen, then scePadGetHandle
bool Pad::try_open_once()
{
    const char *src = "none";
    const int user = pp_user_id(&src); // v8.99: initial, foreground or logged-in user
    if (user == -1)
    {
        if (++open_tries_ <= 3 || open_tries_ % 30 == 0) pp_log_write("input", "Pad::try_open_once", "no user yet (try %d)", open_tries_);
        return false;
    }
    if (user != user_) pp_log_write("input", "Pad::try_open_once", "pad user 0x%08x (%s)", static_cast<unsigned>(user), src);
    user_ = user;
    int h = scePadOpen(user_, 0, 0, nullptr);
    const int open_rc = h;
    if (h < 0)
    {
        const int g = scePadGetHandle(user_, 0, 0);
        if (g >= 0) h = g;
    }
    ++open_tries_;
    if (h < 0)
    {
        if (open_tries_ <= 5 || open_tries_ % 30 == 0)
            pp_log_write("input", "Pad::try_open_once", "pad not available: open 0x%08x, user 0x%08x (try %d)", static_cast<unsigned>(open_rc), static_cast<unsigned>(user_), open_tries_);
        return false;
    }
    handle_ = h;
    g_trigger_applied.store(-1); // v9.87: a new handle - the triggers and the light again
    light_bar_ = 0xFFFFFFFFu;
    light_bar_ = 0xffffffffu; // set the colour again
    read_errors_ = 0;
    scePadSetVibrationMode(handle_, kVibrationModeCompatible);
    pp_log_write("input", "Pad::try_open_once", "pad ready: handle %d (%s), user 0x%08x, after %d tries", handle_, open_rc >= 0 ? "opened" : "existing handle", static_cast<unsigned>(user_), open_tries_);
    return true;
}

void Pad::set_light_bar(std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    if (const int o = g_light_override.load(); o >= 0) // v9.87: Settings > Controller
    {
        r = static_cast<std::uint8_t>((o >> 16) & 255);
        g = static_cast<std::uint8_t>((o >> 8) & 255);
        b = static_cast<std::uint8_t>(o & 255);
    }
    const std::uint32_t packed =
        (static_cast<std::uint32_t>(r) << 16) | (static_cast<std::uint32_t>(g) << 8) | b;
    if (handle_ < 0 || packed == light_bar_)
        return;
    light_bar_ = packed;
    const PadColor color{r, g, b, 0};
    const int result = scePadSetLightBar(handle_, &color);
    if (result != 0)
        sys::log("[HUI] pad scePadSetLightBar=0x%08x", static_cast<unsigned>(result));
}

void Pad::rumble(float strength, float seconds)
{
    strength *= g_rumble_scale.load(); // v9.87: Settings > Controller > Vibration
    if (handle_ < 0 || strength <= 0.0f || seconds <= 0.0f)
        return;
    const float clamped = strength > 1.0f ? 1.0f : strength;
    static bool watcher = false; // v9.87: the stop does not wait for the main loop
    if (!watcher)
    {
        pthread_t t;
        watcher = pthread_create(&t, nullptr, &rumble_watch, nullptr) == 0;
    }
    g_rumble_handle.store(handle_);
    g_rumble_deadline_us.store(now_us() + static_cast<long long>(seconds * 1e6f) + 1);
    // The small motor gives the crisp tick a UI wants; the large one adds
    // weight only to strong effects.
    const PadVibration vibration{
        static_cast<std::uint8_t>(clamped > 0.6f ? (clamped - 0.6f) * 2.5f * 255.0f : 0.0f),
        static_cast<std::uint8_t>(clamped * 255.0f)};
    scePadSetVibration(handle_, &vibration);
    rumble_left_ = seconds;
}

void Pad::tick(float dt)
{
    if (handle_ >= 0 && g_trigger_mode.load() != g_trigger_applied.load()) // v9.87
    {
        g_trigger_applied.store(g_trigger_mode.load());
        apply_trigger(handle_, g_trigger_applied.load());
    }
    if (rumble_left_ <= 0.0f)
        return;
    rumble_left_ -= dt;
    if (rumble_left_ <= 0.0f && handle_ >= 0)
    {
        const PadVibration stop{0, 0};
        scePadSetVibration(handle_, &stop);
    }
}

void Pad::close()
{
    if (handle_ >= 0)
    {
        const PadVibration stop{0, 0};
        scePadSetVibration(handle_, &stop);
        scePadClose(handle_);
    }
    handle_ = -1;
    if (owns_user_service_)
        sceUserServiceTerminate();
    owns_user_service_ = false;
}

std::size_t Pad::read(std::span<PadSample> out)
{
    if (out.empty())
        return 0;
    if (handle_ < 0)
    {
        if (last_state_ != 0) { last_state_ = 0; pp_log_write("input", "Pad::read", "pad state: not open"); }
        if (++retry_wait_ >= 60) { retry_wait_ = 0; try_open_once(); } // v8.91: about once a second
        out[0] = PadSample{};
        return 1;
    }
    RawPadSample raw[64];
    const int limit = static_cast<int>(out.size() < 64 ? out.size() : 64);
    const int count = scePadRead(handle_, raw, limit);
    if (count < 0) // v8.91: a handle that stopped working is reopened
    {
        ++read_errors_;
        if (read_errors_ == 1 || read_errors_ % 60 == 0) pp_log_write("input", "Pad::read", "scePadRead error 0x%08x (x%d)", static_cast<unsigned>(count), read_errors_);
        if (read_errors_ >= 120)
        {
            pp_log_write("input", "Pad::read", "reopening the pad after 2 s of read errors");
            scePadClose(handle_);
            handle_ = -1;
            retry_wait_ = 59;
            read_errors_ = 0;
        }
        return 0;
    }
    read_errors_ = 0;
    if (count == 0)
        return 0;
    { // v8.91: log every change of the pad state
        const RawPadSample &l = raw[count - 1];
        const int st = l.connected == 0 ? 1 : (l.buttons & 0x80000000u) ? 2 : 3;
        if (st != last_state_)
        {
            last_state_ = st;
            pp_log_write("input", "Pad::read", "pad state: %s", st == 1 ? "disconnected" : st == 2 ? "taken by the system (overlay or shell)" : "ok");
        }
    }
    for (int index = 0; index < count; ++index)
    {
        const RawPadSample &r = raw[index];
        PadSample &s = out[static_cast<std::size_t>(index)];
        s.buttons = r.buttons;
        s.left_x = r.left_x;
        s.left_y = r.left_y;
        s.right_x = r.right_x;
        s.right_y = r.right_y;
        s.l2 = r.l2;
        s.r2 = r.r2;
        s.connected = r.connected != 0;
        s.timestamp_us = r.timestamp_us;
        // v1.005: touchpad contacts (normalized), for the browser's trackpad pointer
        {
            const std::uint8_t *td = r.reserved0 + kTouchDataOffset;
            const int n = td[0] > 2 ? 2 : td[0];
            s.touch_count = static_cast<std::uint8_t>(n);
            for (int t = 0; t < n; ++t)
            {
                const std::uint8_t *c = td + 8 + t * 8;
                const int x = c[0] | (c[1] << 8);
                const int y = c[2] | (c[3] << 8);
                if (x >= g_touch_w) g_touch_w = x + 1;
                if (y >= g_touch_h) g_touch_h = y + 1;
                s.touch_x[t] = static_cast<float>(x) / static_cast<float>(g_touch_w);
                s.touch_y[t] = static_cast<float>(y) / static_cast<float>(g_touch_h);
                s.touch_id[t] = c[4];
            }
        }
    }
    return static_cast<std::size_t>(count);
}

} // namespace hui::ps5
