// ps5-homebrew-ui - EGL display and OpenGL 4.6 Core context.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <EGL/egl.h>

namespace hui::ps5
{

// Owns the EGL display, window surface and GL 4.6 Core context. ps5-opengl
// presents fullscreen; with runtime display modes the size is chosen before
// EGL starts, so changing it means close() and open() again. Every GL object
// dies with the context and must be recreated by its owner.
class Display
{
  public:
    Display() = default;
    Display(const Display &) = delete;
    Display &operator=(const Display &) = delete;
    ~Display();

    // Opens at width x height (1920x1080, 2560x1440 or 3840x2160) when the
    // SDK supports runtime display modes, else at the SDK's fixed profile.
    bool open(int width = 1920, int height = 1080);
    bool swap();
    void close();
    // True when the SDK can change the display size at runtime.
    static bool supports_display_modes();
    // v1.004 (PS Play): 60 or 120 Hz, used by the next open(); a TV without 120 Hz stays at 60.
    static void set_refresh(int hz);
    // The refresh rate the output accepted (valid once the first frame was presented); 60 if unknown.
    int refresh_hz() const;

    int width() const
    {
        return width_;
    }
    int height() const
    {
        return height_;
    }
    EGLint last_error() const
    {
        return last_error_;
    }
    // b70: exposed so the system-WebKit probe can make a SHARED EGL context current on its own thread
    // (WKRunLoopInitializeMain needs a current GL context, exactly as the Pegasus browser does).
    EGLDisplay egl_display() const { return display_; }
    EGLContext egl_context() const { return context_; }
    EGLSurface egl_surface() const { return surface_; }
    EGLConfig  egl_config()  const { return config_; }

  private:
    void fail(const char *operation);

    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLConfig  config_ = nullptr; // b70: kept for the WebKit probe shared context
    int width_ = 0;
    int height_ = 0;
    EGLint last_error_ = EGL_SUCCESS;
};

const char *egl_error_name(EGLint error);

} // namespace hui::ps5
