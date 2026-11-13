# v8.22 (a): controller - light bar follows your accent, vibration in PS Play's lists
#  - Light bar: the controller light used the fixed design colour of the app, never the accent
#    chosen in Settings nor the colour of each page. Concepts can now report a live accent
#    (Concept::live_accent); PS Play returns the page accent, so the light changes with it.
#  - Vibration: PS Play's own lists never asked for a rumble, so Settings > Vibration only
#    affected a few standard components. Now a light tick on every move and a firmer one on
#    Cross, everywhere (still off when Vibration is off; repeats while holding are skipped).
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
c = load('src/app/concept.hpp')
c = rep(c, '''    virtual const ConceptInfo &info() const = 0;''', '''    virtual const ConceptInfo &info() const = 0;
    // v8.22: colour for the controller light (default: the design accent)
    virtual gfx::Color live_accent() const { return info().accent; }''')
save('src/app/concept.hpp', c)
sh = load('src/app/shell.cpp')
sh = rep(sh, '''    return concepts_.empty() ? Color::rgb(0xffffff) : concepts_[current_]->info().accent;''',
         '''    return concepts_.empty() ? Color::rgb(0xffffff) : concepts_[current_]->live_accent(); // v8.22''')
save('src/app/shell.cpp', sh)
s = load('src/concepts/psplay.cpp')
s = rep(s, '''    void update(const InputFrame &input_raw, float dt, app::Feedback &feedback) override
    {
        const InputFrame input = merge_pad(input_raw);''', '''    gfx::Color live_accent() const override { return page_accent_; } // v8.22: controller light

    void update(const InputFrame &input_raw, float dt, app::Feedback &feedback) override
    {
        const InputFrame input = merge_pad(input_raw);
        // v8.22: haptic ticks in PS Play's own lists (the shell drops them when Vibration is off)
        if (input.nav != Direction::none && !input.nav_repeat)
            feedback.rumble(0.18f, 0.03f);
        if (input.is_pressed(Action::confirm))
            feedback.rumble(0.35f, 0.05f);''')
save('src/concepts/psplay.cpp', s)
print('patch_v822_a_controller: ok')
