# v9.24 (d): web panel remote - "not all buttons work, the two analog sticks and the touchpad are missing" (user).
#  Cause: the page sent L3 (0x2), R3 (0x4) and Touch (0x10000) but phone_tick's kMap did not list them; the server
#  already stored lx/ly/rx/ry (pp_webui.c /api/pad) but nothing read them. Now: L3/R3/touch mapped; merge_pad passes the
#  phone sticks as the real sticks (only while the controller's own sticks rest). Web: two draggable analog sticks and
#  a centre touchpad (tap = touchpad click, swipe = arrow), stick updates at most every 40 ms.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
p = load('src/concepts/psplay.cpp')
p = rep(p, '''extern "C" { extern volatile std::uint32_t g_webui_pad_bits; } // v8.14: WebUI remote''', '''extern "C" { extern volatile std::uint32_t g_webui_pad_bits; } // v8.14: WebUI remote
extern "C" { extern volatile std::uint8_t g_webui_pad_lx, g_webui_pad_ly, g_webui_pad_rx, g_webui_pad_ry; } // v9.24''')
p = rep(p, '''                {0x0100, Action::jump_prev}, {0x0200, Action::jump_next}};''', '''                {0x0100, Action::jump_prev}, {0x0200, Action::jump_next},
                {0x0002, Action::l3}, {0x0004, Action::r3}, {0x10000, Action::touch}}; // v9.24: were ignored''')
p = rep(p, '''    InputFrame merge_pad(const InputFrame &in) const
    {
        if (pad_inject_ == 0)
            return in;
        InputFrame out = in;
        out.pressed |= pad_inject_;
        pad_inject_ = 0;
        return out;
    }''', '''    InputFrame merge_pad(const InputFrame &in) const
    {
        // v9.24: the phone's analog sticks (web remote), 0..255 with 128 at rest
        const int lx = g_webui_pad_lx, ly = g_webui_pad_ly, rx = g_webui_pad_rx, ry = g_webui_pad_ry;
        const auto off = [](int v) { return v < 116 || v > 140; };
        const bool web_l = off(lx) || off(ly), web_r = off(rx) || off(ry);
        if (pad_inject_ == 0 && !web_l && !web_r)
            return in;
        InputFrame out = in;
        out.pressed |= pad_inject_;
        pad_inject_ = 0;
        const auto f = [](int v) { return std::clamp((static_cast<float>(v) - 128.0f) / 127.0f, -1.0f, 1.0f); };
        if (web_l && std::fabs(out.stick_x) < 0.1f && std::fabs(out.stick_y) < 0.1f) { out.stick_x = f(lx); out.stick_y = f(ly); }
        if (web_r && std::fabs(out.stick2_x) < 0.1f && std::fabs(out.stick2_y) < 0.1f) { out.stick2_x = f(rx); out.stick2_y = f(ry); }
        return out;
    }''')
save('src/concepts/psplay.cpp', p)
w = load('webui/app.js')
w = rep(w, '''      <div class="rrow">${k('l3', 'L3')}${k('touch', 'Touch')}${k('menu', 'Options')}${k('r3', 'R3')}</div>''', '''      <div class="rsticks"><div class="stick" data-s="l"><i></i></div><div class="tpad">Touchpad<br><small>tap = click &middot; swipe = arrows</small></div><div class="stick" data-s="r"><i></i></div></div>
      <div class="rrow">${k('l3', 'L3')}${k('touch', 'Touch')}${k('menu', 'Options')}${k('r3', 'R3')}</div>''')
w = rep(w, '''    const send = m => fetch('/api/pad?mask=' + m).catch(() => {});''', '''    let mask = 0, tmr = 0; const st = {lx: 128, ly: 128, rx: 128, ry: 128}; // v9.24: sticks keep the pressed buttons
    const send = m => { mask = parseInt(m, 16) || 0; fetch('/api/pad?mask=' + m).catch(() => {}); };
    const hx = n => n.toString(16);
    const push = () => { if (tmr) return; tmr = setTimeout(() => { tmr = 0;
      fetch(`/api/pad?mask=${hx(mask)}&lx=${hx(st.lx)}&ly=${hx(st.ly)}&rx=${hx(st.rx)}&ry=${hx(st.ry)}`).catch(() => {}); }, 40); };
    $$('.stick', v).forEach(s => { const knob = s.firstElementChild, sd = s.dataset.s;
      const set = (x, y) => { knob.style.transform = `translate(${x * 38}px,${y * 38}px)`; st[sd + 'x'] = Math.round(128 + x * 127); st[sd + 'y'] = Math.round(128 + y * 127); push(); };
      const mv = e => { const r = s.getBoundingClientRect(); let x = (e.clientX - r.left - r.width / 2) / (r.width / 2), y = (e.clientY - r.top - r.height / 2) / (r.height / 2);
        const l = Math.hypot(x, y); if (l > 1) { x /= l; y /= l; } set(x, y); };
      s.addEventListener('pointerdown', e => { e.preventDefault(); s.setPointerCapture(e.pointerId); mv(e); });
      s.addEventListener('pointermove', e => { if (s.hasPointerCapture(e.pointerId)) mv(e); });
      ['pointerup', 'pointercancel'].forEach(t => s.addEventListener(t, () => set(0, 0)));
    });
    const tp = $('.tpad', v); let t0 = null;
    tp.addEventListener('pointerdown', e => { e.preventDefault(); t0 = {x: e.clientX, y: e.clientY}; tp.classList.add('press'); });
    tp.addEventListener('pointerup', e => { tp.classList.remove('press'); if (!t0) return; const dx = e.clientX - t0.x, dy = e.clientY - t0.y; t0 = null;
      const id = Math.hypot(dx, dy) < 30 ? 'touch' : Math.abs(dx) > Math.abs(dy) ? (dx > 0 ? 'right' : 'left') : (dy > 0 ? 'down' : 'up');
      send(BITS[id]); setTimeout(() => send('0'), 90); if (navigator.vibrate) navigator.vibrate(8); });''')
save('webui/app.js', w)
c = load('webui/app.css')
c += '''
/* v9.24: remote - analog sticks and touchpad */
.rsticks{display:flex;align-items:center;justify-content:space-between;gap:14px;margin:14px 0}
.stick{width:116px;height:116px;border-radius:50%;background:rgba(255,255,255,.07);border:1px solid rgba(255,255,255,.16);position:relative;touch-action:none;flex:none}
.stick>i{position:absolute;left:33px;top:33px;width:50px;height:50px;border-radius:50%;background:rgba(255,255,255,.38);transition:transform .05s}
.tpad{flex:1;min-width:0;height:104px;border-radius:18px;background:rgba(255,255,255,.06);border:1px solid rgba(255,255,255,.16);display:flex;flex-direction:column;align-items:center;justify-content:center;text-align:center;color:rgba(255,255,255,.6);font-size:14px;touch-action:none;user-select:none}
.tpad small{opacity:.6;font-size:11px}
.tpad.press{background:rgba(255,255,255,.15)}
'''
save('webui/app.css', c)
print('patch_v924_d_remote: ok')
