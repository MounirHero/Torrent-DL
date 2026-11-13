// ps5-homebrew-ui - The shell: switches between designs and draws shared chrome.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/shell.hpp"

#include "core/save_file.hpp"
#include "platform/ps5/system.hpp"
#include "ui/glyphs.hpp"
#include "ui/motion.hpp"

#include <algorithm>
#include <cstdio>

#include <sys/resource.h>
extern "C" int sceKernelGetCpuTemperature(int *celsius);                                   // v9.84: the FPS panel
extern "C" void hui_heap_stats(std::size_t *live_bytes, std::size_t *peak_bytes, std::size_t *blocks, std::size_t *failures);
extern "C" void hui_mem_budgets(std::size_t *flex_free, std::size_t *direct_total);
extern "C" std::size_t hui_big_live(void); // v9.96

namespace hui::app
{

namespace
{

using gfx::Color;

constexpr float kTransitionSeconds = 0.5f;
constexpr float kBannerSeconds = 3.2f;
// v6.3: il touchpad va al design (PS Play: pannello notifiche), non alla shell
constexpr std::uint32_t kShellActions =
    action_bit(Action::page_prev) | action_bit(Action::page_next);

std::string settings_path(const std::string &data_root)
{
    return data_root + "/settings.bin";
}

} // namespace

Settings Shell::load_settings(const std::string &data_root)
{
    Settings settings;
    std::string data;
    if (save::read_file(settings_path(data_root), &data))
    {
        const save::Decoded decoded = save::decode(save::Kind::settings, data);
        if (!decoded.ok || !decode_settings(decoded.payload, &settings))
            sys::log("[HUI] settings unreadable (%s), using defaults", decoded.error.c_str());
    }
    return settings;
}

Shell::Shell(const ui::Fonts &fonts, const demo::Catalog &catalog, std::string data_root,
             std::uint32_t glass_texture)
    : fonts_(fonts), data_root_(std::move(data_root)), settings_(load_settings(data_root_)),
      context_{fonts_, catalog, telemetry_, settings_}, glass_texture_(glass_texture)
{
    for (ConceptFactory factory : concept_registry())
        concepts_.push_back(factory(context_));
    if (!concepts_.empty())
    {
        current_ = static_cast<std::size_t>(settings_.concept_index) % concepts_.size();
        previous_ = current_;
        concepts_[current_]->enter();
    }
    banner_ = kBannerSeconds;
}

audio::SoundSet Shell::sound_set() const
{
    return concepts_.empty() ? audio::SoundSet::glass : concepts_[current_]->live_sounds(); // v9.94
}

gfx::Color Shell::accent() const
{
    return concepts_.empty() ? Color::rgb(0xffffff) : concepts_[current_]->live_accent(); // v8.22
}

bool Shell::take_settings_changed()
{
    const bool changed = settings_changed_;
    settings_changed_ = false;
    return changed;
}

void Shell::save_settings()
{
    // v9.84: after PS Play's jailbreak the process sees the real root, where "/download0" is not the title's folder:
    // every save failed silently and the volumes, Show FPS and the rest came back at their defaults. The same file
    // through the sandbox's real path is the one read at the next start (before the jailbreak).
    const std::string payload = save::encode(save::Kind::settings, 1, encode_settings(settings_));
    std::string error = save::write_atomic(settings_path(data_root_), payload);
    if (!error.empty() && data_root_.rfind("/download0", 0) == 0)
    {
        const std::string real = "/mnt/sandbox/PSPL47000_000" + data_root_;
        (void)save::ensure_directory(real);
        const std::string again = save::write_atomic(settings_path(real), payload);
        if (again.empty()) error.clear();
        else error += " / " + again;
    }
    if (!error.empty())
        sys::log("[HUI] settings save failed: %s", error.c_str());
}

void Shell::show(std::size_t index, bool animate)
{
    if (concepts_.empty())
        return;
    index %= concepts_.size();
    if (index == current_)
        return;
    previous_ = current_;
    current_ = index;
    concepts_[current_]->enter();
    banner_ = kBannerSeconds;
    if (animate)
        transition_.start(settings_.reduced_motion ? 0.2f : kTransitionSeconds);
    else
        transition_.running = false;
    settings_.concept_index = static_cast<int>(current_);
    save_delay_ = 1.5f;
}

void Shell::set_info_open(bool open)
{
    info_open_ = open;
}

void Shell::update(const InputFrame &input, float dt)
{
    feedback_.clear();
    if (concepts_.empty())
        return;
    if (!welcomed_)
    {
        welcomed_ = true;
        // v7.96: niente suono d'avvio (richiesta utente)
    }

    const int count = static_cast<int>(concepts_.size());
    if (count > 1 &&
        (input.is_pressed(Action::page_next) || input.is_pressed(Action::page_prev)))
    {
        direction_ = input.is_pressed(Action::page_next) ? 1 : -1;
        show(static_cast<std::size_t>((static_cast<int>(current_) + direction_ + count) % count),
             true);
        feedback_.play(audio::Cue::tab, 1.0f, direction_ > 0 ? 0.3f : -0.3f);
    }
    if (info_open_ && input.is_pressed(Action::back))
    {
        info_open_ = false;
        feedback_.play(audio::Cue::modal_close);
    }

    // The active design sees everything the shell does not use; nothing at
    // all while the info panel covers it.
    InputFrame forwarded = input;
    // Con un solo design registrato (PS Play standalone) L1/R1 non servono
    // allo switcher: vanno girati al design, che li usa per i tab GAMES/MEDIA/TOOLS.
    std::uint32_t shell_mask = kShellActions;
    if (concepts_.size() <= 1)
        shell_mask &= ~(action_bit(Action::page_prev) | action_bit(Action::page_next));
    forwarded.pressed &= ~shell_mask;
    forwarded.released &= ~shell_mask;
    forwarded.held &= ~shell_mask;
    if (info_open_)
    {
        forwarded = InputFrame{};
        forwarded.connected = input.connected;
    }
    concepts_[current_]->update(forwarded, dt, feedback_);

    { // v10.02: a volume changed anywhere (Music page arrows, the control center, voice) is saved like the sliders -
      // some places changed it without raising settings_changed, so the app restarted with the old volume
        static int last_music = -1, last_sfx = -1, last_ui = -1;
        if (last_music < 0) { last_music = settings_.music_volume; last_sfx = settings_.sfx_volume; last_ui = settings_.ui_volume; }
        if (settings_.music_volume != last_music || settings_.sfx_volume != last_sfx || settings_.ui_volume != last_ui)
        {
            last_music = settings_.music_volume; last_sfx = settings_.sfx_volume; last_ui = settings_.ui_volume;
            context_.settings_changed = true;
        }
    }
    if (context_.settings_changed)
    {
        context_.settings_changed = false;
        settings_changed_ = true;
        save_delay_ = 0.75f; // sliders change every frame: save once they rest
    }
    if (save_delay_ > 0.0f)
    {
        save_delay_ -= dt;
        if (save_delay_ <= 0.0f)
            save_settings();
    }

    transition_.update(dt);
    banner_ = std::max(0.0f, banner_ - dt);
    banner_show_.target = banner_ > 0.0f && !info_open_ ? 1.0f : 0.0f;
    banner_show_.update(dt, 10.0f);
    info_show_.target = info_open_ ? 1.0f : 0.0f;
    info_show_.update(dt, settings_.reduced_motion ? 40.0f : 14.0f);
    telemetry_.uptime += static_cast<double>(dt);
}

void Shell::record(Frame &frame, const Concept &design, float opacity, float dx, float scale)
{
    frame.reset();
    frame.glass_texture = glass_texture_;
    if (opacity < 1.0f || dx != 0.0f || scale != 1.0f)
    {
        for (gfx::DrawList *list : {&frame.scene, &frame.overlay})
        {
            list->push_opacity(opacity);
            list->push_transform(scale, gfx::kVirtualWidth * 0.5f, gfx::kVirtualHeight * 0.5f, dx,
                                 0.0f);
        }
    }
    design.draw(frame);
}

void Shell::rehearse()
{
    if (!concepts_.empty())
        record(frames_[0], *concepts_[current_], 1.0f, 0.0f, 1.0f);
}

void Shell::draw_chrome()
{
    const ConceptInfo &info = concepts_[current_]->info();
    const ui::GlyphStyle glyphs = ui::GlyphStyle::dark();
    const Color white = Color::rgb(0xffffff);
    char text[96];

    // ---- switcher banner: "L1  03 / 12  Name  R1", then the tagline ----
    const float banner = banner_show_.value;
    if (banner > 0.01f && concepts_.size() > 1) // v7.19: con una sola app il banner non serve
    {
        std::snprintf(text, sizeof(text), "%02zu / %02zu", current_ + 1, concepts_.size());
        const float count_w = fonts_.mono.measure(text, 22);
        const float name_w = fonts_.semibold.measure(info.name, 28);
        const float l1 = ui::button_width(ui::Button::l1, 36);
        const float width = 28 + l1 + 22 + count_w + 20 + name_w + 22 + l1 + 28;
        const float x = 960 - width * 0.5f;
        const float y = 34 - 30 * (1.0f - banner);
        chrome_.push_opacity(banner);
        chrome_.shadow({x, y + 10, width, 64}, 32, 30, Color::rgb(0x000000, 0.45f));
        chrome_.bordered_rect({x, y, width, 64}, 32, Color::rgb(0x0b0d16, 0.88f), 1.5f,
                              info.accent.with_alpha(0.55f));
        float cursor = x + 28;
        ui::draw_button(chrome_, fonts_, glyphs, ui::Button::l1, cursor, y + 32, 36);
        cursor += l1 + 22;
        ui::text(chrome_, fonts_.mono, text, cursor, y + 40, 22, white.with_alpha(0.6f));
        cursor += count_w + 20;
        ui::text(chrome_, fonts_.semibold, info.name, cursor, y + 42, 28, white);
        cursor += name_w + 22;
        ui::draw_button(chrome_, fonts_, glyphs, ui::Button::r1, cursor, y + 32, 36);
        const float tag_w = fonts_.regular.measure(info.tagline, 20) + 40;
        chrome_.rounded_rect({960 - tag_w * 0.5f, y + 74, tag_w, 36}, 18,
                             Color::rgb(0x0b0d16, 0.7f));
        ui::text(chrome_, fonts_.regular, info.tagline, 960, y + 99, 20, white.with_alpha(0.82f),
                 gfx::Align::center);
        chrome_.pop_opacity();
    }

    // ---- info panel: a frosted drawer on the right ----
    const float show = info_show_.value;
    if (show > 0.01f)
    {
        constexpr float kWidth = 660.0f;
        const float x = gfx::kVirtualWidth - kWidth * tween::clamp01(show) + 40.0f * (1.0f - show);
        chrome_.rounded_rect({0, 0, gfx::kVirtualWidth, gfx::kVirtualHeight}, 0,
                             Color::rgb(0x000000, 0.35f * show));
        chrome_.push_opacity(tween::clamp01(show));
        const gfx::Rect panel{x, 0, kWidth + 40, gfx::kVirtualHeight};
        chrome_.glass(glass_texture_, panel, 0, white);
        chrome_.rounded_rect(panel, 0, Color::rgb(0x0a0c14, 0.72f));
        chrome_.line(x, 0, x, gfx::kVirtualHeight, 2, info.accent.with_alpha(0.7f));

        const float left = x + 56;
        float y = 110;
        std::snprintf(text, sizeof(text), "DESIGN %02zu OF %02zu", current_ + 1, concepts_.size());
        ui::text(chrome_, fonts_.semibold, text, left, y, 18, info.accent, gfx::Align::left, 3.0f);
        y += 62;
        ui::text(chrome_, fonts_.display, info.name, left, y, 46, white);
        y += 20;
        for (const std::string &line : fonts_.regular.font->wrap(info.tagline, 24, kWidth - 112))
        {
            y += 34;
            ui::text(chrome_, fonts_.regular, line, left, y, 24, white.with_alpha(0.75f));
        }
        y += 70;
        ui::text(chrome_, fonts_.semibold, "WHAT IT SHOWS", left, y, 18, white.with_alpha(0.55f),
                 gfx::Align::left, 3.0f);
        y += 14;
        for (const char *technique : info.techniques)
        {
            bool first = true;
            for (const std::string &line : fonts_.regular.font->wrap(technique, 22, kWidth - 150))
            {
                y += first ? 40 : 30;
                if (first)
                    chrome_.circle(left + 6, y - 8, 4, info.accent);
                first = false;
                ui::text(chrome_, fonts_.regular, line, left + 28, y, 22, white.with_alpha(0.9f));
            }
        }
        y += 70;
        ui::text(chrome_, fonts_.semibold, "SOURCE", left, y, 18, white.with_alpha(0.55f),
                 gfx::Align::left, 3.0f);
        y += 40;
        ui::text(chrome_, fonts_.mono, info.source, left, y, 21, white.with_alpha(0.9f));
        y += 34;
        std::snprintf(text, sizeof(text), "sound set: %s", audio::sound_set_name(info.sounds));
        ui::text(chrome_, fonts_.mono, text, left, y, 21, white.with_alpha(0.6f));

        const ui::Hint hints[] = {
            {ui::Button::l1, "Switch design", ui::Button::r1},
            {ui::Button::touchpad, "Close"},
        };
        ui::HintLayout layout;
        layout.size = 34;
        layout.text_size = 22;
        ui::draw_hints(chrome_, fonts_, glyphs, hints, 2, left, false, layout);
        if (!version_.empty())
        {
            std::snprintf(text, sizeof(text), "ps5-homebrew-ui %s", version_.c_str());
            ui::text(chrome_, fonts_.regular, text, left, 952, 18, white.with_alpha(0.4f));
        }
        chrome_.pop_opacity();
    }

    if (settings_.show_fps && telemetry_.fps > 0.0f)
    {
        // v7.74: in alto al centro, compatto; v9.84: + console temperature, PS Play's CPU use and memory (once a second)
        static double last = -10.0, cpu_prev = 0.0, wall_prev = 0.0;
        static int temp = 0, cpu = 0;
        static unsigned long mem_mb = 0, flex_mb = 0;
        if (telemetry_.uptime - last >= 1.0)
        {
            last = telemetry_.uptime;
            int t = 0;
            if (sceKernelGetCpuTemperature(&t) == 0) temp = t;
            struct rusage ru {};
            if (getrusage(RUSAGE_SELF, &ru) == 0)
            {
                const double c = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6 + ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
                const double w = telemetry_.uptime;
                if (wall_prev > 0.0 && w > wall_prev) cpu = static_cast<int>(100.0 * (c - cpu_prev) / (w - wall_prev) / 13.0 + 0.5); // 13 cores for apps
                cpu_prev = c;
                wall_prev = w;
            }
            std::size_t live = 0, peak = 0, blocks = 0, fails = 0, flex = 0, direct = 0;
            hui_heap_stats(&live, &peak, &blocks, &fails);
            hui_mem_budgets(&flex, &direct);
            // v9.96: PS Play's own use = heap + the big blocks (were left out); next to it the memory the console gives apps
            // (the "free" figure shown before was only the small flexible budget - a few MB - and looked like the console's RAM)
            mem_mb = static_cast<unsigned long>((live + hui_big_live()) >> 20);
            flex_mb = static_cast<unsigned long>(direct >> 20);
        }
        std::snprintf(text, sizeof(text), "%.0f FPS  \xC2\xB7  %.1f ms  \xC2\xB7  %d\xC2\xB0" "C  \xC2\xB7  CPU %d%%  \xC2\xB7  RAM %lu MB / %.1f GB",
                      static_cast<double>(telemetry_.fps), static_cast<double>(telemetry_.average_ms), temp, cpu, mem_mb, static_cast<double>(flex_mb) / 1024.0);
        const float w = fonts_.mono.measure(text, 20) + 32;
        const float x = (1920.0f - w) * 0.5f;
        chrome_.rounded_rect({x, 12, w, 34}, 17, Color::rgb(0x000000, 0.6f));
        ui::text(chrome_, fonts_.mono, text, x + 16, 36, 20, white.with_alpha(0.92f));
    }
}

} // namespace hui::app
