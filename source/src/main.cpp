// ps5-homebrew-ui - Application entry point.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Opens the display, controller and audio, then runs the shell every frame:
// read input, update, play the sounds it asked for, draw, present. Lifecycle
// markers and frame pacing are logged for hardware runs.

#include "app/shell.hpp"
#include "app/tour.hpp"
#include "audio/cues.hpp"
#include "audio/mixer.hpp"
#include "audio/music.hpp"
#include "core/frame_stats.hpp"
#include "core/input.hpp"
#include "core/save_file.hpp"
#include "core/settings.hpp"
#include "psplay/paths.hpp"
#include "psplay/display_rate.hpp" // v1.004: 60/120 Hz
#include <cstdio>
#include <unistd.h>
#include "core/version.hpp"
#include "demo/catalog.hpp"
#include "gfx/canvas.hpp"
#include "gfx/renderer.hpp"
#include "platform/ps5/audio_out.hpp"
#include "platform/ps5/display_egl.hpp"
#include "psplay/hen.hpp"
#include "psplay/plog.hpp"    // b83: crash reporter + log in the Matrix (relaunch) mode
#include "psplay/version.hpp" // b83: PSPLAY_VERSION_FULL
#include <cmath>
#include <pthread.h>
#include "psplay/jailbreak.hpp"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include "platform/ps5/pad.hpp"
#include "platform/ps5/system.hpp"
#include "ui/fonts.hpp"

#include <cstring>
#include <GL/glcorearb.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <span>
#include <string>
#include <vector>

extern "C" void hui_heap_stats(std::size_t *live_bytes, std::size_t *peak_bytes,
                               std::size_t *blocks, std::size_t *failures);

namespace
{

constexpr const char *kAssets = "/app0/assets";
// Settings live in the title's own save area.
constexpr const char *kDataRoot = "/download0/hui";
// Development output (the tour's pictures and report, the log). A title's
// sandbox has no /data, so it lives in the title's own storage. While the
// title runs, a PC can *read* the folder over FTP as
// /mnt/sandbox/<TITLE_ID>_000/download0/hui/dev, but cannot write there.
constexpr const char *kDevRoot = "/download0/hui/dev";
// Requests therefore come in through the install folder, which a PC can
// write: /data/homebrew/<TITLE_ID>/dev/request.txt is /app0/dev/request.txt
// here. One line: "tour <design id|all> <token>" or "quit - <token>". A
// request is honoured once per token (the last one is remembered in kDevRoot).
constexpr const char *kRequestPath = "/app0/dev/request.txt";
// How long a finished tour stays up so the PC can copy its evidence (the
// storage is unmounted when the title closes) before the app closes itself.
constexpr double kCollectSeconds = 240.0;
// Quarter of a quarter: the title's storage is small and a tour takes
// hundreds of pictures. Enough to compare layout and colour with the PC's.
constexpr int kCaptureWidth = 480;
constexpr int kCaptureHeight = 270;

void log_heap(std::uint64_t frames)
{
    std::size_t live = 0;
    std::size_t peak = 0;
    std::size_t blocks = 0;
    std::size_t failures = 0;
    hui_heap_stats(&live, &peak, &blocks, &failures);
    hui::sys::log("[HUI] heap frames=%llu live=%zu peak=%zu blocks=%zu failures=%zu",
                  static_cast<unsigned long long>(frames), live, peak, blocks, failures);
}

// Opens at *resolution (an index into Settings::kResolutions), falling back
// to 1080p; *resolution reports the mode that opened.
// b52: the display mode PS Play opened (= what the TV takes), read by the WebKit test (src/ppcore/wk_probe.c)
extern "C" { int pp_display_w = 1920, pp_display_h = 1080; }

// b70: the system-WebKit probe runs on its own thread and WKRunLoopInitializeMain needs a CURRENT GL context there
// (the Pegasus browser does exactly this: eglMakeCurrent before the WebKit run loop). We keep a pointer to the app's
// Display and expose a C entry point that creates a SHARED context off it and makes it current on the calling thread.
static hui::ps5::Display *g_pp_display = nullptr;
extern "C" int pp_egl_make_shared_current(void)
{
    if (!g_pp_display) return -1;
    EGLDisplay dpy = g_pp_display->egl_display();
    EGLContext share = g_pp_display->egl_context();
    EGLSurface surf = g_pp_display->egl_surface();
    EGLConfig  cfg = g_pp_display->egl_config();
    if (dpy == EGL_NO_DISPLAY || share == EGL_NO_CONTEXT) return -2;
    // already current on this thread? then nothing to do
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) return 1;
    eglBindAPI(EGL_OPENGL_API);
    const EGLint attrs[] = { EGL_CONTEXT_MAJOR_VERSION_KHR, 4, EGL_CONTEXT_MINOR_VERSION_KHR, 6,
                             EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, share, attrs);
    if (ctx == EGL_NO_CONTEXT) return -3;
    (void)surf; // b70b: do NOT reuse the main render surface - it is bound to the render thread; make our own pbuffer
    // try a dedicated 1x1 pbuffer first (WebKit renders offscreen; it only needs a current context)
    const EGLint pb[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
    EGLSurface pbuf = eglCreatePbufferSurface(dpy, cfg, pb);
    if (pbuf != EGL_NO_SURFACE && eglMakeCurrent(dpy, pbuf, pbuf, ctx)) return 0;
    // some PS5 EGL builds are surfaceless-capable: try EGL_NO_SURFACE
    if (eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) return 0;
    if (pbuf != EGL_NO_SURFACE) eglDestroySurface(dpy, pbuf);
    eglDestroyContext(dpy, ctx);
    return -4;
}

bool open_display(hui::ps5::Display &display, int *resolution)
{
    using hui::Settings;
    const Settings::Resolution &mode = Settings::kResolutions[*resolution];
    if (display.open(mode.width, mode.height))
    {
        hui::sys::log("[HUI] display mode %s %dx%d", mode.label, display.width(), display.height());
        return true;
    }
    if (*resolution == 0)
        return false;
    hui::sys::log("[HUI] display mode %s failed, using 1080p", mode.label);
    *resolution = 0;
    return display.open(Settings::kResolutions[0].width, Settings::kResolutions[0].height);
}

bool load_font(hui::gfx::Renderer &renderer, const char *name, hui::gfx::Font *font,
               hui::ui::FontRef *ref)
{
    std::string data;
    const std::string path = std::string(kAssets) + "/fonts/" + name;
    if (!hui::save::read_file(path, &data) || !font->load(data))
    {
        hui::sys::log("[HUI] font %s failed: %s", name, font->error().c_str());
        return false;
    }
    ref->font = font;
    ref->texture = renderer.batch().create_font_texture(*font);
    return true;
}

// v6.6: font display selezionabile (Impostazioni > APP > Font, richiede riavvio)
static const char *psplay_font_display()
{
    for (const char *p : {"/data/ps_play/font.txt", "/download0/ps_play/font.txt"})
    {
        if (FILE *f = std::fopen(p, "rb"))
        {
            int v = 0;
            const int r = std::fscanf(f, "%d", &v);
            std::fclose(f);
            if (r == 1 && v == 1)
            {
                // v8.90: Bebas has no accented letters - with Spanish, French or German use Montserrat
                if (FILE *lf = std::fopen("/data/ps_play/lang.txt", "rb"))
                {
                    int lang = 0;
                    const int lr = std::fscanf(lf, "%d", &lang);
                    std::fclose(lf);
                    if (lr == 1 && lang >= 2) return "montserrat-medium.huifont";
                }
                return "bebas.huifont";
            }
            break;
        }
    }
    return "montserrat-medium.huifont";
}

// The frame as drawn, bottom row first, as a 24-bit BMP (tour pictures).
bool save_picture(const std::string &path, int width, int height)
{
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    const std::uint32_t row = (static_cast<std::uint32_t>(width) * 3 + 3) & ~3u;
    const std::uint32_t size = 54 + row * static_cast<std::uint32_t>(height);
    unsigned char header[54] = {'B', 'M'};
    const auto put = [&](int at, std::uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
            header[at + i] = static_cast<unsigned char>(value >> (8 * i));
    };
    put(2, size);
    put(10, 54);
    put(14, 40);
    put(18, static_cast<std::uint32_t>(width));
    put(22, static_cast<std::uint32_t>(height));
    header[26] = 1;
    header[28] = 24;
    put(34, size - 54);
    std::FILE *file = std::fopen(path.c_str(), "wb");
    if (file == nullptr)
        return false;
    bool ok = std::fwrite(header, 1, sizeof(header), file) == sizeof(header);
    std::vector<unsigned char> line(row);
    for (int y = 0; ok && y < height; ++y)
    {
        const unsigned char *in = pixels.data() + static_cast<std::size_t>(y) * width * 4;
        for (int x = 0; x < width; ++x)
        {
            line[static_cast<std::size_t>(x) * 3 + 0] = in[x * 4 + 2];
            line[static_cast<std::size_t>(x) * 3 + 1] = in[x * 4 + 1];
            line[static_cast<std::size_t>(x) * 3 + 2] = in[x * 4 + 0];
        }
        ok = std::fwrite(line.data(), 1, line.size(), file) == line.size();
    }
    return std::fclose(file) == 0 && ok;
}

} // namespace



extern "C" int sceSystemServiceLoadExec(const char *path, const char **arguments); // b82: relaunch this same app

// b82: Matrix Browser hold loop (single-app WebKit mode). The WebKit bring-up has already run in THIS process; keep
// the process - and its app sandbox, which the WebProcess spawn needs - alive and on screen until the user leaves.
// Exit gesture: hold L1 + R1 + Options together for ~1 s. Returns so main() can relaunch PS Play. (Compositing the
// page onto this EGL surface is the next step; for now the screen is cleared to a dark slate so the user can see
// Matrix mode is live and the controller still responds.)
// ---------------------------------------------------------------------------------------------------------------------
// b83: Matrix Browser, relaunch mode - the WebKit engine (src/ppcore/wk_probe.c, same pipeline as the in-app mode) runs
// on its own thread and hands ARGB frames to matrix_sink(); this loop uploads the latest frame as a GL texture, draws it
// full screen with a cursor, and turns the pad into mouse / wheel events. b82 only cleared the screen to a dark slate.
extern "C" {
int wk_engine_start_standalone(int cssw, int cssh, float dpr, const char *url, void (*sink)(const unsigned char *, int, int, float));
void wk_engine_input(int kind, int x, int y, int dx, int dy); // 1 click, 2 move, 3 wheel, 4 back, 5 reload, 6 stop
void wk_engine_open(const char *url);
void wk_engine_stop(void);
int wk_engine_state(void);
int wk_engine_frames(void);
void wk_engine_css_size(int *w, int *h);
const char *wk_probe2_status(void);
}
namespace
{
struct MatrixFrame
{
    pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
    std::vector<unsigned char> pixels; // ARGB32, device pixels (the sink copies: WebKit reuses its buffer)
    int w = 0, h = 0;
    float dpr = 1.0f;
    unsigned serial = 0;
};
MatrixFrame g_mframe;
void matrix_sink(const unsigned char *argb, int w, int h, float dpr)
{
    if (!argb || w <= 0 || h <= 0) return;
    pthread_mutex_lock(&g_mframe.mx);
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
    if (g_mframe.pixels.size() != n) g_mframe.pixels.resize(n);
    std::memcpy(g_mframe.pixels.data(), argb, n);
    g_mframe.w = w; g_mframe.h = h; g_mframe.dpr = dpr; ++g_mframe.serial;
    pthread_mutex_unlock(&g_mframe.mx);
}
GLuint matrix_compile(GLenum type, const char *src)
{
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[512] = {}; glGetShaderInfoLog(sh, sizeof log, nullptr, log); hui::sys::log("[MATRIX] shader: %s", log); }
    return sh;
}
// a textured quad program (GL core: no fixed function). ARGB32 from Cairo = BGRA bytes in memory -> GL_BGRA.
struct MatrixGL
{
    GLuint prog = 0, vao = 0, vbo = 0, tex = 0, cursor = 0;
    GLint u_rect = -1, u_tex = -1, u_tint = -1;
    bool init()
    {
        static const char *vs = "#version 330 core\nlayout(location=0) in vec2 p; uniform vec4 rect; out vec2 uv;\n"
                                "void main(){ uv = vec2(p.x, p.y); vec2 q = rect.xy + p * rect.zw; gl_Position = vec4(q.x*2.0-1.0, 1.0-q.y*2.0, 0.0, 1.0); }\n";
        static const char *fs = "#version 330 core\nin vec2 uv; uniform sampler2D tex; uniform vec4 tint; out vec4 o;\n"
                                "void main(){ vec4 c = texture(tex, uv); o = vec4(c.rgb, 1.0) * tint; }\n";
        prog = glCreateProgram();
        GLuint v = matrix_compile(GL_VERTEX_SHADER, vs), f = matrix_compile(GL_FRAGMENT_SHADER, fs);
        glAttachShader(prog, v); glAttachShader(prog, f); glLinkProgram(prog);
        GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        glDeleteShader(v); glDeleteShader(f);
        if (!ok) { hui::sys::log("[MATRIX] program link failed"); return false; }
        u_rect = glGetUniformLocation(prog, "rect"); u_tex = glGetUniformLocation(prog, "tex"); u_tint = glGetUniformLocation(prog, "tint");
        static const float quad[8] = {0, 0, 1, 0, 0, 1, 1, 1};
        glGenVertexArrays(1, &vao); glBindVertexArray(vao);
        glGenBuffers(1, &vbo); glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        { // the cursor: a 24x24 white arrow with a dark outline, drawn as a texture (no second program needed)
            static unsigned char px[24 * 24 * 4];
            for (int y = 0; y < 24; ++y) for (int x = 0; x < 24; ++x)
            {
                const bool in = x <= y && x + y <= 24 && y < 22, edge = in && (x == 0 || x + y >= 23 || y >= 20 || x == y);
                unsigned char *q = px + (y * 24 + x) * 4;
                q[0] = q[1] = q[2] = edge ? 20 : 255; q[3] = in ? 255 : 0;
            }
            glGenTextures(1, &cursor); glBindTexture(GL_TEXTURE_2D, cursor);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 24, 24, 0, GL_BGRA, GL_UNSIGNED_BYTE, px);
        }
        return true;
    }
    void draw(GLuint t, float x, float y, float w, float h, float a, bool blend)
    {
        glUseProgram(prog); glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, t); glUniform1i(u_tex, 0);
        glUniform4f(u_rect, x, y, w, h); glUniform4f(u_tint, a, a, a, 1.0f);
        if (blend) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (blend) glDisable(GL_BLEND);
    }
};
} // namespace

static void matrix_browser_loop(hui::ps5::Display &display, const char *url)
{
    using namespace hui;
    const int dw = display.width(), dh = display.height();
    // CSS viewport = 1920x1080 at every display mode; the backing scale (dw/1920) makes 4K pixel-exact (adaptive in the engine)
    const int cssw = 1920, cssh = 1080;
    MatrixGL gl;
    const bool gl_ok = gl.init();
    sys::log("[MATRIX] display %dx%d, GL %s, starting the WebKit engine for %s", dw, dh, gl_ok ? "ok" : "FAILED", url);
    wk_engine_start_standalone(cssw, cssh, dw / 1920.0f, url, matrix_sink);

    ps5::Pad pad;
    pad.open();
    PadSample samples[64];
    const std::uint32_t kExitCombo = pad_bits::kOptions | pad_bits::kL1 | pad_bits::kR1;
    float cx = cssw / 2.0f, cy = cssh / 2.0f; // cursor in CSS pixels
    std::uint32_t prev_buttons = 0;
    int held_ms = 0, total_ms = 0, last_move_ms = 0, tex_w = 0, tex_h = 0;
    unsigned shown_serial = 0;
    bool splash_hidden = false;
    std::int64_t previous = sys::monotonic_us();
    for (;;)
    {
        const std::size_t count = pad.read(samples);
        const std::int64_t now = sys::monotonic_us();
        const int dt_ms = static_cast<int>((now - previous) / 1000);
        previous = now;
        total_ms += dt_ms;
        bool combo = false;
        PadSample last {};
        for (std::size_t i = 0; i < count; ++i)
        {
            last = samples[i];
            if ((samples[i].buttons & kExitCombo) == kExitCombo) combo = true;
            const std::uint32_t pressed = samples[i].buttons & ~prev_buttons;
            prev_buttons = samples[i].buttons;
            if (pressed & pad_bits::kCross)    wk_engine_input(1, static_cast<int>(cx), static_cast<int>(cy), 0, 0);
            if (pressed & pad_bits::kCircle)   wk_engine_input(4, 0, 0, 0, 0);
            if (pressed & pad_bits::kTriangle) wk_engine_input(5, 0, 0, 0, 0);
            if (pressed & pad_bits::kSquare)   wk_engine_open(url); // home
            if (pressed & pad_bits::kUp)    wk_engine_input(3, 0, 0, 0, 240);
            if (pressed & pad_bits::kDown)  wk_engine_input(3, 0, 0, 0, -240);
            if (pressed & pad_bits::kL2)    wk_engine_input(3, 0, 0, 0, 900);   // page up
            if (pressed & pad_bits::kR2)    wk_engine_input(3, 0, 0, 0, -900);  // page down
        }
        if (count)
        {
            // left stick: cursor (accelerated), right stick: scroll
            const float lx = (last.left_x - 128) / 128.0f, ly = (last.left_y - 128) / 128.0f;
            const float rx = (last.right_x - 128) / 128.0f, ry = (last.right_y - 128) / 128.0f;
            const float dead = 0.14f;
            if (std::abs(lx) > dead || std::abs(ly) > dead)
            {
                const float speed = 900.0f * dt_ms / 1000.0f; // CSS px per second at full tilt
                cx += lx * std::abs(lx) * speed; cy += ly * std::abs(ly) * speed;
                if (cx < 0) cx = 0; if (cy < 0) cy = 0; if (cx > cssw - 1) cx = cssw - 1; if (cy > cssh - 1) cy = cssh - 1;
                if (total_ms - last_move_ms >= 33) { last_move_ms = total_ms; wk_engine_input(2, static_cast<int>(cx), static_cast<int>(cy), 0, 0); }
            }
            if (std::abs(ry) > dead || std::abs(rx) > dead)
            {
                if (total_ms - last_move_ms >= 33) { last_move_ms = total_ms; wk_engine_input(3, 0, 0, static_cast<int>(-rx * 40), static_cast<int>(-ry * 40)); }
            }
        }
        held_ms = combo ? (held_ms + dt_ms) : 0;
        if (held_ms >= 900) { sys::log("[MATRIX] exit gesture (L1+R1+Options)"); break; }
        if (wk_engine_state() == 3) { sys::log("[MATRIX] engine loop ended"); break; }
        if (wk_engine_state() == 0 && total_ms > 5000) { sys::log("[MATRIX] engine did not start: %s", wk_probe2_status()); break; }

        // newest frame -> texture
        if (gl_ok)
        {
            pthread_mutex_lock(&g_mframe.mx);
            if (g_mframe.serial != shown_serial && g_mframe.w > 0)
            {
                glBindTexture(GL_TEXTURE_2D, gl.tex);
                if (g_mframe.w != tex_w || g_mframe.h != tex_h)
                {
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, g_mframe.w, g_mframe.h, 0, GL_BGRA, GL_UNSIGNED_BYTE, g_mframe.pixels.data());
                    tex_w = g_mframe.w; tex_h = g_mframe.h;
                }
                else glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, g_mframe.w, g_mframe.h, GL_BGRA, GL_UNSIGNED_BYTE, g_mframe.pixels.data());
                shown_serial = g_mframe.serial;
            }
            pthread_mutex_unlock(&g_mframe.mx);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, dw, dh);
        glClearColor(0.06f, 0.07f, 0.10f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        if (gl_ok && tex_w > 0)
        {
            gl.draw(gl.tex, 0, 0, 1, 1, 1.0f, false);
            gl.draw(gl.cursor, cx / cssw, cy / cssh, 24.0f / cssw, 24.0f / cssh, 1.0f, true);
        }
        if (!display.swap()) { sys::log("[MATRIX] swap failed; leaving"); break; }
        if (!splash_hidden && total_ms > 300) { splash_hidden = sys::hide_splash_screen(); sys::log("[MATRIX] splash hidden=%d", splash_hidden ? 1 : 0); }
        if (total_ms % 5000 < dt_ms) sys::log("[MATRIX] t=%d s, frames %d, state %d: %s", total_ms / 1000, wk_engine_frames(), wk_engine_state(), wk_probe2_status());
        sys::sleep_us(4000);
    }
    wk_engine_stop();
    pad.close();
}

namespace hui::app { bool is_ptdl(); bool is_pyms(); } // Torrent & DL (PTDL00000), PYMS (PYMS00000): src/concepts/registry.cpp

int main(int argc, char **argv)
{
    using namespace hui;
    // v1.005: ppweb.elf relaunches PS Play with "-webonly" to keep the web panel reachable after the app is closed.
    // In that mode we force the web panel on and write a marker the app reads to stay out of the way (no BGM, no
    // autoplay, panel served in the background). Without this the relaunch opened the full UI, which is why the panel
    // "only worked with the app open" - the helper was reopening the whole app instead of a background panel.
    bool web_only = false;
    for (int i = 1; i < argc; ++i)
        if (argv[i] && std::strcmp(argv[i], "-webonly") == 0) web_only = true;
    if (web_only)
    {
        ::mkdir(kDataRoot, 0777);
        ::mkdir("/data/ps_play/config", 0777);
        if (FILE *wf = std::fopen("/data/ps_play/config/webpanel.on", "wb")) { std::fputs("1\n", wf); std::fclose(wf); }
        if (FILE *mf = std::fopen("/data/ps_play/config/webonly.flag", "wb")) { std::fputs("1\n", mf); std::fclose(mf); }
        sys::log("[HUI] started in -webonly background mode (web panel kept alive)");
    }
    sys::log("[HUI] entry");
    sys::log("[HUI] storage dir=%d", save::ensure_directory(kDataRoot) ? 1 : 0);

    // The display opens at the saved resolution (1080p if that fails).
    const Settings saved = app::Shell::load_settings(kDataRoot);
    int resolution = ps5::Display::supports_display_modes() ? saved.resolution : 0;
    { // v1.004: 120 Hz output (frame generation up to 120 fps) when chosen in Settings; applied before EGL starts
        int hz = 60;
        if (FILE *hf = std::fopen("/data/ps_play/config/display_hz.txt", "rb")) { if (std::fscanf(hf, "%d", &hz) != 1) hz = 60; std::fclose(hf); }
        ps5::Display::set_refresh(hz);
        sys::log("[HUI] refresh requested %d Hz", hz == 120 ? 120 : 60);
    }
    ps5::Display display;
    if (!open_display(display, &resolution))
    {
        sys::log("[HUI] fatal: display open failed");
        sys::park();
    }
    pp_display_w = display.width(); pp_display_h = display.height(); // b52: for the WebKit test
    g_pp_display = &display; // b70: let the WebKit probe share this EGL context

    // b82: Matrix Browser mode via self-relaunch (single-app architecture). PS Play IS Matrix Browser - this one
    // eboot contains the full WebKit (Matrix) code path. The system WebKit's WebProcess cannot spawn inside PS Play's
    // already-running process, but it can in a freshly launched one that still has an app sandbox. So opening the
    // Matrix Browser tile writes a mode marker and relaunches this same app (sceSystemServiceLoadExec). On that next
    // boot we see the marker HERE and run the WebKit browser instead of the PS Play UI; leaving the browser relaunches
    // once more, and because the marker is gone PS Play comes back. The legacy MTRX00001 title check is kept so a
    // separately-installed Matrix Browser app still works.
    {
        static const char *const kMatrixMarker = "/data/ps_play/config/matrix.mode";
        const bool via_marker = (::access(kMatrixMarker, F_OK) == 0) && !hui::app::is_ptdl() && !hui::app::is_pyms(); // entered from the PS Play tile (never Torrent & DL or PYMS)
        bool is_matrix = via_marker;
        if (!is_matrix)
        {
            if (FILE *pf = std::fopen("/app0/sce_sys/param.json", "rb"))
            {
                char buf[4096]; size_t n = std::fread(buf, 1, sizeof buf - 1, pf); buf[n] = 0; std::fclose(pf);
                if (std::strstr(buf, "MTRX00001")) is_matrix = true; // standalone Test Browser app (its own title)
            }
        }
        if (is_matrix)
        {
            // Clear the marker immediately: if the browser crashes, the next launch is normal PS Play, never a
            // boot-loop into a crashing WebKit mode. (A title-launched Test Browser app has no marker - harmless.)
            char url[2048] = "https://www.google.com/";
            if (FILE *mf = std::fopen(kMatrixMarker, "rb")) { if (std::fgets(url, sizeof url, mf)) { char *nl = std::strchr(url, '\n'); if (nl) *nl = 0; } std::fclose(mf); }
            if (!std::strncmp(url, "1", 1) && !url[1]) std::snprintf(url, sizeof url, "https://www.google.com/"); // a b82 marker
            ::remove(kMatrixMarker);
            // b83: the crash reporter and the log file FIRST (b82 had neither here: every death in this mode was invisible)
            psplay::log::init(PSPLAY_VERSION_FULL " [matrix]");
            psplay::log::install_crash_handler();
            psplay::log::set_root(psplay::data_root()); // /data/ps_play/logs - same files as the normal mode
            psplay::log::set_ctx(psplay::log::Ctx::page, "matrix-relaunch");
            PPL_I("matrix", "entering Matrix Browser (WebKit) via %s, url %s - getting root first", via_marker ? "marker" : "title", url);
            sys::log("[MATRIX] entering Matrix Browser (WebKit) via %s - getting root first", via_marker ? "marker" : "title");
            // get root FIRST (same chain PS Play uses), so WebKit's system libraries can be loaded
            bool root = psplay::hen_already_root() || psplay::jailbreak_root() || psplay::hen_jailbreak_ipc()
                        || psplay::helper_jailbreak() || (psplay::helper_selflaunch() && psplay::helper_jailbreak());
            psplay::g_root = root || psplay::hen_already_root();
            PPL_I("matrix", "%s", root ? "root OK" : "root FAILED (WebKit libs may not load)");
            matrix_browser_loop(display, url);   // b83: the real browser loop (engine thread + GL frames + pad input)
            std::fflush(nullptr);
            if (via_marker)
            {
                // entered from the PS Play tile: relaunch PS Play (the marker is gone -> normal UI)
                PPL_I("matrix", "exit -> relaunch PS Play");
                sceSystemServiceLoadExec("/app0/eboot.bin", nullptr);
            }
            else
            {
                // standalone Test Browser app (launched from its own MTRX00001 tile): /app0 IS this app, so
                // relaunching it would loop straight back into WebKit mode. Return to the system home instead.
                PPL_I("matrix", "standalone exit -> return to home");
                sceSystemServiceLoadExec("exit", nullptr);
            }
            sys::park();
            return 0;
        }
    }

    gfx::Renderer renderer;
    gfx::Font regular;
    gfx::Font semibold;
    gfx::Font display_font;
    gfx::Font mono;
    gfx::Font pixel;
    gfx::Font hand;
    gfx::Font bebas;   // b96: Social C headlines
    ui::Fonts fonts;
    if (!renderer.init() ||
        !load_font(renderer, "inter-regular.huifont", &regular, &fonts.regular) ||
        !load_font(renderer, "inter-semibold.huifont", &semibold, &fonts.semibold) ||
        !load_font(renderer, psplay_font_display(), &display_font, &fonts.display) ||
        !load_font(renderer, "dejavu-sans-mono.huifont", &mono, &fonts.mono) ||
        !load_font(renderer, "press-start-2p.huifont", &pixel, &fonts.pixel) ||
        !load_font(renderer, "patrick-hand.huifont", &hand, &fonts.hand))
    {
        sys::log("[HUI] fatal: renderer init failed");
        sys::park();
    }
    if (!load_font(renderer, "bebas.huifont", &bebas, &fonts.title)) fonts.title = ui::FontRef{};   // b96: optional (callers fall back to display)
    demo::Catalog catalog;
    const std::int64_t art_start = sys::monotonic_us();
    if (!catalog.build_covers(renderer, fonts))
        sys::log("[HUI] cover art failed; designs draw without it");
    sys::log("[HUI] cover art %zu covers in %lld ms", catalog.size(),
             static_cast<long long>((sys::monotonic_us() - art_start) / 1000));

    ps5::Pad pad;
    pad.open();
    InputTracker tracker;
    audio::Mixer mixer;
    // The music stream attaches to the mixer before the audio thread starts.
    audio::MusicPlayer music;
    // v5.6: niente musica di sottofondo nell'app (richiesta utente);
    // la pagina Musica usa il proprio player on-demand
    const int tracks = 0;
    (void)music;
    sys::log("[HUI] music songs=%d", tracks);
    ps5::AudioOut audio_out;
    audio_out.start(mixer);
    audio::SoundBank sounds;
    const auto bank = sounds.load(std::string(kAssets) + "/audio/sfx");
    sys::log("[HUI] sounds files=%d rejected=%d", bank.files, bank.rejected);
    for (const std::string &error : bank.errors)
        sys::log("[HUI] sound rejected %s", error.c_str());

    app::Shell shell(fonts, catalog, kDataRoot, renderer.glass_texture());
    shell.context().mixer = &mixer;
    const std::string version = read_content_version("/app0/sce_sys/param.json");
    shell.set_version(version);
    sys::log("[HUI] version %s designs=%zu", version.empty() ? "unknown" : version.c_str(),
             shell.concept_count());

    // A tour request turns this launch into an unattended validation run:
    // every design is shown with scripted input, pictures and a report are
    // written to kDevRoot, and the app closes itself a while later.
    std::unique_ptr<app::Tour> tour;
    save::ensure_directory(kDevRoot);
    const std::string handled_path = std::string(kDevRoot) + "/handled.txt";
    const std::string report_path = std::string(kDevRoot) + "/tour/report.txt";
    bool quit_requested = false;
    const auto poll_request = [&]()
    {
        std::string request;
        if (!save::read_file(kRequestPath, &request, 256))
            return;
        char verb[16] = {};
        char argument[64] = {};
        char token[64] = {};
        if (std::sscanf(request.c_str(), "%15s %63s %63s", verb, argument, token) != 3)
            return;
        std::string handled;
        save::read_file(handled_path, &handled, 128);
        if (handled == token)
            return; // this request was honoured by an earlier launch (or frame)
        save::write_atomic(handled_path, token);
        if (std::strcmp(verb, "quit") == 0)
        {
            quit_requested = true;
        }
        else if (std::strcmp(verb, "tour") == 0 && !tour)
        {
            save::ensure_directory(std::string(kDevRoot) + "/tour");
            std::remove(report_path.c_str()); // a new report must not be taken for an old one
            const bool all = std::strcmp(argument, "all") == 0;
            tour = std::make_unique<app::Tour>(shell, all ? std::string() : std::string(argument));
            sys::log("[HUI] tour requested: %s token=%s", argument, token);
        }
    };
    poll_request();
    double collect_wait = -1.0; // seconds a finished tour has waited to be collected

    std::int64_t previous = sys::monotonic_us();
    std::uint64_t frames = 0;
    FrameStats stats;
    // The FPS readout averages over half a second so the number is readable.
    double fps_seconds = 0.0;
    int fps_frames = 0;
    PadSample samples[64];
    gfx::Canvas capture;
    std::int64_t last_frame_start = sys::monotonic_us();
    for (;;)
    {
        const std::int64_t now = sys::monotonic_us();
        // Animation time is start-to-start (one full frame), not the gap
        // between the previous swap returning and this frame beginning.
        float dt = frames == 0 ? 1.0f / 60.0f : static_cast<float>(now - last_frame_start) / 1e6f;
        last_frame_start = now;
        if (dt > 0.05f)
            dt = 0.05f; // a hitch must not teleport the animations
        const std::size_t count = pad.read(samples);
        InputFrame input = tracker.update(std::span<const PadSample>(samples, count),
                                          static_cast<std::uint64_t>(now));
        if (tour)
            input = tour->step(dt);

        shell.update(input, dt);
        if (shell.take_settings_changed())
        {
            const Settings &settings = shell.settings();
            mixer.set_bus_gain(audio::Bus::music,
                               Settings::gain(settings.music_volume) * psplay::g_eq_gain);
            mixer.set_bus_gain(audio::Bus::sfx, Settings::gain(settings.sfx_volume));
            mixer.set_bus_gain(audio::Bus::ui, Settings::gain(settings.ui_volume));
            InputSettings input_settings = tracker.settings();
            input_settings.swap_confirm = settings.swap_confirm;
            tracker.set_settings(input_settings);
        }
        const app::Feedback &feedback = shell.feedback();
        for (const audio::CueEvent &event : feedback.cues)
        {
            sounds.play(mixer, event.set == audio::SoundSet::count ? shell.sound_set() : event.set,
                        event);
            if (event.cue == audio::Cue::complete || event.cue == audio::Cue::welcome)
                music.duck();
        }
        if (shell.settings().haptics && feedback.rumble_strength > 0.0f)
            pad.rumble(feedback.rumble_strength, feedback.rumble_seconds);
        pad.tick(dt);
        if (shell.settings().light_bar)
        {
            const gfx::Color accent = shell.accent();
            pad.set_light_bar(static_cast<std::uint8_t>(accent.r * 255.0f),
                              static_cast<std::uint8_t>(accent.g * 255.0f),
                              static_cast<std::uint8_t>(accent.b * 255.0f));
        }
        music.pump(dt);

        shell.compose(renderer);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        renderer.present(0, display.width(), display.height());
        if (tour && !tour->capture().empty())
        {
            // The picture is the same frame drawn once more into a small
            // off-screen target: reading the display surface back is slow, and
            // a quarter-size picture is enough to compare with the PC render.
            if (capture.texture() == 0)
                capture.create(kCaptureWidth, kCaptureHeight, 1);
            capture.bind();
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.present(capture.framebuffer(), kCaptureWidth, kCaptureHeight);
            glBindFramebuffer(GL_FRAMEBUFFER, capture.framebuffer());
            const std::string path = std::string(kDevRoot) + "/tour/" + tour->capture() + ".bmp";
            const bool ok = save_picture(path, kCaptureWidth, kCaptureHeight);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            sys::log("[HUI] tour picture %s ok=%d", tour->capture().c_str(), ok ? 1 : 0);
            tour->capture_done();
            last_frame_start = sys::monotonic_us(); // saving is slow; the frame was not
        }
        if (!display.swap())
        {
            sys::log("[HUI] fatal: swap failed frame=%llu error=%s",
                     static_cast<unsigned long long>(frames),
                     ps5::egl_error_name(display.last_error()));
            sys::park();
        }
        ++frames;
        const std::int64_t presented = sys::monotonic_us();
        const float frame_ms = static_cast<float>(presented - previous) / 1000.0f;
        app::Telemetry &telemetry = shell.telemetry();
        if (frames == 1)
        {
            sys::log("[HUI] first-swap ok shapes=%zu draws=%zu", renderer.last_instances(),
                     renderer.last_draw_calls());
            psplay::display_hz() = display.refresh_hz(); // v1.004: what the TV accepted (120 needs a 120 Hz TV)
            sys::log("[HUI] refresh accepted %d Hz", psplay::display_hz().load());
            const bool hidden = sys::hide_splash_screen();
            sys::log("[HUI] ready splash_hidden=%d", hidden ? 1 : 0);
            log_heap(frames);
        }
        else
        {
            stats.add(static_cast<double>(frame_ms));
            telemetry.push(frame_ms);
            if (tour)
                tour->record_frame(frame_ms, renderer.last_draw_calls(), renderer.last_instances());
        }
        previous = presented;
        telemetry.draw_calls = renderer.last_draw_calls();
        telemetry.instances = renderer.last_instances();
        telemetry.voices = mixer.active_voices();
        fps_seconds += static_cast<double>(frame_ms) / 1000.0;
        ++fps_frames;
        if (fps_seconds >= 0.5)
        {
            telemetry.fps = static_cast<float>(fps_frames / fps_seconds);
            telemetry.average_ms = static_cast<float>(fps_seconds * 1000.0 / fps_frames);
            fps_seconds = 0.0;
            fps_frames = 0;
        }

        if (tour && tour->finished())
        {
            std::string report;
            for (const std::string &line : tour->report())
            {
                sys::log("[HUI] %s", line.c_str());
                report += line + "\n";
            }
            save::write_atomic(report_path, report);
            sys::log("[HUI] tour finished designs=%zu", tour->report().size());
            // The storage is unmounted when the title closes, so the app stays
            // up for a while: the PC copies the evidence, then the app closes.
            tour.reset();
            collect_wait = 0.0;
        }
        if (collect_wait >= 0.0)
            collect_wait += static_cast<double>(frame_ms) / 1000.0;
        if (frames % 60 == 0)
        {
            poll_request();
            if (sys::quit_request().load()) // v7.74: chiusura chiesta dall'app (home)
                quit_requested = true;
            if (quit_requested || collect_wait > kCollectSeconds)
            {
                sys::log("[HUI] closing: %s",
                         quit_requested ? "quit requested" : "tour evidence window over");
                pad.close();
                sys::quit();
            }
        }
        if (stats.count() == 600)
        {
            char summary[160];
            stats.format(summary, sizeof(summary));
            sys::log("[HUI] %s draws=%zu shapes=%zu", summary, renderer.last_draw_calls(),
                     renderer.last_instances());
            sys::log("[HUI] audio grains=%llu errors=%llu voices=%d music=%s underruns=%llu",
                     static_cast<unsigned long long>(audio_out.grains()),
                     static_cast<unsigned long long>(audio_out.errors()), mixer.active_voices(),
                     music.current().c_str(),
                     static_cast<unsigned long long>(mixer.stream_underruns()));
            stats.reset();
            if (frames % 3600 < 600)
                log_heap(frames);
        }
    }
}
