# v9.33 (b): web panel Settings published off screen before the console's Settings page was ever opened.
# web_tick draws the settings off screen to publish them, but the row table (web_row_tool_, which rows are actions)
# is filled only by update_settings, so before the first visit the snapshot marked every row by an empty table.
# Same fix as web_setting (v9.32): if web_rows_known_ is false, run update_settings once with an empty input
# (keeping the selection) before drawing.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
REL = 'src/concepts/psplay.cpp'
s = load(REL)
a = '''            web_set_t_ = clock_;
            web_set_pub_t_ = -10.0;
            sr_mute_ = true;
            gfx::DrawList scratch;
            draw_settings(scratch);'''
b = '''            web_set_t_ = clock_;
            web_set_pub_t_ = -10.0;
            // v9.33: the row table (web_row_tool_: which rows are actions) is filled only by update_settings - build it
            // first, as web_setting does (v9.32), so the off-screen snapshot is right before Settings is opened here
            if (!web_rows_known_) { InputFrame none; const int ks = settings_sel_; update_settings(none, feedback); settings_sel_ = ks; }
            sr_mute_ = true;
            gfx::DrawList scratch;
            draw_settings(scratch);'''
assert s.count(a) == 1, 'web_tick settings block not found'
s = s.replace(a, b)
save(REL, s)
print('patch_v933_b_web_settings_rows: ok')
