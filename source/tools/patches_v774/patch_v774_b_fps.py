# v7.74 (b): "Mostra FPS" in alto al centro, compatto (FPS e millisecondi per fotogramma)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:90], s.count(old))
    return s.replace(old, new)
s = load('src/app/shell.cpp')
s = rep(s, '''        std::snprintf(text, sizeof(text), "%3.0f FPS  %4.1f ms  %zu draws  %zu shapes",
                      static_cast<double>(telemetry_.fps),
                      static_cast<double>(telemetry_.average_ms), telemetry_.draw_calls,
                      telemetry_.instances);
        const float w = fonts_.mono.measure(text, 18) + 28;
        chrome_.rounded_rect({20, 1036, w, 30}, 8, Color::rgb(0x000000, 0.55f));
        ui::text(chrome_, fonts_.mono, text, 34, 1058, 18, white.with_alpha(0.9f));''', '''        // v7.74: in alto al centro, compatto
        std::snprintf(text, sizeof(text), "%.0f FPS  \\xC2\\xB7  %.1f ms", static_cast<double>(telemetry_.fps),
                      static_cast<double>(telemetry_.average_ms));
        const float w = fonts_.mono.measure(text, 20) + 32;
        const float x = (1920.0f - w) * 0.5f;
        chrome_.rounded_rect({x, 12, w, 34}, 17, Color::rgb(0x000000, 0.6f));
        ui::text(chrome_, fonts_.mono, text, x + 16, 36, 20, white.with_alpha(0.92f));''')
save('src/app/shell.cpp', s)
print('patch_v774_b_fps: ok')
