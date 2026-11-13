/*
 * pp_touchpad.hpp — PS Play v1.005: the DualSense touchpad as a laptop trackpad.
 *
 * Ported from ProsperoWeb (src/core/touchpad_model.cpp, GPL-3.0-or-later). Pure
 * logic, no I/O: the caller feeds the contacts of each frame (normalized 0..1,
 * from InputFrame::touch_*) and takes the accumulated output.
 *
 *  - one finger moves the pointer relatively, with acceleration: kPointerGain px
 *    per pad width below kAccelLowSpeed, rising linearly to kMaxAcceleration x
 *    that at kAccelHighSpeed (pad widths per second). Motion starts once the
 *    finger travelled kTapSlop, or after kTapMaxMs, so a tap does not nudge it;
 *  - a tap (one finger, up within kTapMaxMs, travel < kTapSlop, the pad's button
 *    not pressed meanwhile) is a click;
 *  - two fingers scroll (kScrollGain px per pad width); fingers down = page down
 *    unless natural scrolling is on. The pointer stays put until all are lifted;
 *  - while the pad's button is held, motion has no slop (the press is the click).
 * Distances along y are scaled by the pad's aspect ratio, so equal finger travel
 * moves the pointer equally in both directions.
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace psplay {

class PpTouchpad {
  public:
    static constexpr float kPointerGain = 900.0f;   // px per pad width
    static constexpr float kMaxAcceleration = 3.0f;
    static constexpr float kAccelLowSpeed = 0.25f;  // pad widths per second
    static constexpr float kAccelHighSpeed = 2.5f;  // pad widths per second
    static constexpr float kScrollGain = 1600.0f;   // px per pad width
    static constexpr std::uint64_t kTapMaxMs = 180;
    static constexpr float kTapSlop = 0.02f;        // pad widths
    static constexpr float kAspect = 1080.0f / 1920.0f; // DualSense

    struct Output {
        float px = 0.0f, py = 0.0f; // pointer motion, px
        float sx = 0.0f, sy = 0.0f; // scroll, px (positive y = content down)
        int clicks = 0;
    };

    void set_natural_scroll(bool natural) { natural_ = natural; }

    // Every finger now on the pad: lifted fingers first, then moves and new ones.
    void update(int count, const float *xs, const float *ys, const std::uint8_t *ids,
                std::uint64_t now_ms) {
        if (count > 2) count = 2;
        // lifted
        for (int i = 0; i < n_;) {
            bool present = false;
            for (int c = 0; c < count; ++c)
                if (ids[c] == f_[i].id) present = true;
            if (!present) finger_up(f_[i].id, now_ms);
            else ++i;
        }
        // moved / new
        for (int c = 0; c < count; ++c) {
            const Finger *f = find(ids[c]);
            if (!f) finger_down(ids[c], xs[c], ys[c], now_ms);
            else if (f->x != xs[c] || f->y != ys[c]) finger_move(ids[c], xs[c], ys[c], now_ms);
        }
    }

    // The pad's physical button: a touch during which it was pressed is not a tap.
    void set_pressed(bool pressed) {
        pressed_ = pressed;
        if (pressed) { pressed_during_ = true; moving_ = true; }
    }

    // Drops every finger without a tap (focus changed, page left).
    void reset() {
        n_ = 0; multi_ = false; moving_ = false; pressed_during_ = false; out_ = Output{};
    }

    Output take() { Output o = out_; out_ = Output{}; return o; }
    int fingers() const { return n_; }

  private:
    struct Finger { int id = 0; float x = 0, y = 0; std::uint64_t t = 0; };

    Finger *find(int id) {
        for (int i = 0; i < n_; ++i) if (f_[i].id == id) return &f_[i];
        return nullptr;
    }
    void centroid(float &cx, float &cy) const {
        cx = cy = 0.0f;
        for (int i = 0; i < n_; ++i) { cx += f_[i].x; cy += f_[i].y; }
        const float n = static_cast<float>(n_ > 0 ? n_ : 1);
        cx /= n; cy /= n;
    }

    void finger_down(int id, float x, float y, std::uint64_t now) {
        if (find(id)) { finger_move(id, x, y, now); return; }
        if (n_ == 0) {
            start_t_ = now; start_x_ = x; start_y_ = y; travel_ = 0.0f;
            moving_ = pressed_; multi_ = false; pressed_during_ = pressed_;
        }
        if (n_ < 2) f_[n_++] = {id, x, y, now};
        if (n_ >= 2) multi_ = true;
    }

    void finger_move(int id, float x, float y, std::uint64_t now) {
        Finger *f = find(id);
        if (!f) { finger_down(id, x, y, now); return; }
        if (n_ >= 2) { // two fingers: scroll by the centroid's motion
            float bx, by, ax, ay;
            centroid(bx, by);
            *f = {id, x, y, now};
            centroid(ax, ay);
            const float sign = natural_ ? -1.0f : 1.0f;
            out_.sx += sign * (ax - bx) * kScrollGain;
            out_.sy += sign * (ay - by) * kAspect * kScrollGain;
            return;
        }
        if (multi_) { *f = {id, x, y, now}; return; } // rest of a scroll: pointer stays
        travel_ = std::max(travel_, std::hypot(x - start_x_, (y - start_y_) * kAspect));
        if (!moving_) {
            if (travel_ < kTapSlop && now - start_t_ <= kTapMaxMs) return; // maybe a tap
            moving_ = true; // past the slop: move by everything since the touch began
            move_pointer(x - start_x_, (y - start_y_) * kAspect, now - start_t_);
        } else {
            move_pointer(x - f->x, (y - f->y) * kAspect, now - f->t);
        }
        *f = {id, x, y, now};
    }

    void move_pointer(float dx, float dy, std::uint64_t dt_ms) {
        const float dt = static_cast<float>(dt_ms > 0 ? dt_ms : 1) / 1000.0f;
        const float speed = std::hypot(dx, dy) / dt;
        const float t = std::clamp((speed - kAccelLowSpeed) / (kAccelHighSpeed - kAccelLowSpeed),
                                   0.0f, 1.0f);
        const float gain = kPointerGain * (1.0f + (kMaxAcceleration - 1.0f) * t);
        out_.px += dx * gain;
        out_.py += dy * gain;
    }

    void finger_up(int id, std::uint64_t now) {
        int i = 0;
        while (i < n_ && f_[i].id != id) ++i;
        if (i == n_) return;
        for (int k = i; k + 1 < n_; ++k) f_[k] = f_[k + 1];
        --n_;
        if (n_ > 0) return;
        if (!multi_ && !pressed_during_ && now - start_t_ <= kTapMaxMs && travel_ < kTapSlop)
            out_.clicks++;
    }

    Finger f_[2];
    int n_ = 0;
    bool pressed_ = false;
    std::uint64_t start_t_ = 0;
    float start_x_ = 0.0f, start_y_ = 0.0f;
    float travel_ = 0.0f;
    bool moving_ = false;
    bool multi_ = false;
    bool pressed_during_ = false;
    bool natural_ = false;
    Output out_;
};

}  // namespace psplay
