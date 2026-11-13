#!/usr/bin/env python3
# PS Play v9.94 - the home layouts' navigation sounds, synthesized from scratch (sines, noise, envelopes). Nothing is taken
# from any console. Writes assets/audio/sfx/<ps4|xmb|xbox|nswitch|steam>/<cue>_NN.wav, 48 kHz mono 16-bit.
import math, random, struct, wave, os, sys
SR = 48000
root = sys.argv[1] if len(sys.argv) > 1 else '.'
CUES = ['back_01','error_01','focus_01','focus_02','launch_01','modal_close_01','modal_open_01','notify_01','open_01','resume_01',
        'saved_01','select_01','slider_01','slider_02','slider_03','tab_01','toggle_01','toggle_02','toggle_03','welcome_01']
def env(t, a, d):  # attack, exponential decay
    return (t / a if t < a else math.exp(-(t - a) / d))
def tone(f0, f1, dur, wave_='sine', a=0.003, d=0.05, harm=(), noise=0.0, lp=1.0, seed=1):
    rnd = random.Random(seed); n = int(dur * SR); out = []; ph = 0.0; prev = 0.0
    for i in range(n):
        t = i / SR; f = f0 + (f1 - f0) * (t / dur); ph += 2 * math.pi * f / SR
        if wave_ == 'sine': v = math.sin(ph)
        elif wave_ == 'tri': v = 2 / math.pi * math.asin(math.sin(ph))
        elif wave_ == 'square': v = 0.6 if math.sin(ph) >= 0 else -0.6
        else: v = math.sin(ph)
        for k, g in harm: v += g * math.sin(ph * k)
        if noise: v += noise * (rnd.random() * 2 - 1)
        prev = prev + lp * (v - prev)  # one-pole low-pass (lp 1 = off)
        out.append(prev * env(t, a, d))
    return out
def mix(*parts, gap=0.0):
    res = []; off = 0
    for p in parts:
        start = int(off)
        if len(res) < start + len(p): res += [0.0] * (start + len(p) - len(res))
        for i, v in enumerate(p): res[start + i] += v
        off += gap * SR
    return res
def save(path, s, gain):
    peak = max(1e-6, max(abs(v) for v in s)); k = gain / peak
    with wave.open(path, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
        w.writeframes(b''.join(struct.pack('<h', int(max(-1, min(1, v * k)) * 32767)) for v in s))
def theme(name):
    # each theme: a palette of building blocks; every cue is made from them
    if name == 'ps4':
        tick = lambda f: tone(f, f, 0.09, 'sine', 0.002, 0.025, harm=((2, 0.15),))
        up = lambda a, b: mix(tone(a, a, 0.16, 'sine', 0.003, 0.05), tone(b, b, 0.22, 'sine', 0.003, 0.07), gap=0.07)
        dn = lambda a, b: mix(tone(a, a, 0.14, 'sine', 0.003, 0.05), tone(b, b, 0.2, 'sine', 0.003, 0.06), gap=0.06)
        base = 1320
    elif name == 'xmb':
        tick = lambda f: tone(f, f * 0.98, 0.16, 'sine', 0.004, 0.05, harm=((3, 0.08),), noise=0.18, lp=0.35)
        up = lambda a, b: mix(tone(a, a, 0.35, 'sine', 0.004, 0.12, harm=((2.76, 0.25),)), tone(b, b, 0.45, 'sine', 0.004, 0.16, harm=((2.76, 0.25),)), gap=0.09)
        dn = lambda a, b: mix(tone(a, a, 0.3, 'sine', 0.004, 0.1, harm=((2.76, 0.2),)), tone(b, b, 0.35, 'sine', 0.004, 0.12), gap=0.08)
        base = 880
    elif name == 'xbox':
        tick = lambda f: mix(tone(f * 0.3, f * 0.22, 0.07, 'tri', 0.001, 0.02), tone(f, f, 0.02, 'square', 0.0005, 0.006, lp=0.5))
        up = lambda a, b: tone(a * 0.6, b, 0.16, 'square', 0.002, 0.05, lp=0.25)
        dn = lambda a, b: tone(a, b * 0.6, 0.16, 'square', 0.002, 0.05, lp=0.25)
        base = 1100
    elif name == 'nswitch':
        tick = lambda f: mix(tone(f * 1.6, f * 1.6, 0.02, 'sine', 0.0003, 0.004, noise=0.6, lp=0.8), tone(f, f, 0.05, 'sine', 0.001, 0.012))
        up = lambda a, b: mix(tone(a * 1.2, a * 1.2, 0.08, 'sine', 0.001, 0.025), tone(b * 1.2, b * 1.2, 0.12, 'sine', 0.001, 0.035), gap=0.05)
        dn = lambda a, b: mix(tone(a * 1.2, a * 1.2, 0.07, 'sine', 0.001, 0.02), tone(b * 1.2, b * 1.2, 0.1, 'sine', 0.001, 0.03), gap=0.05)
        base = 1568
    else:  # steam
        tick = lambda f: tone(f * 0.75, f * 0.75, 0.04, 'square', 0.001, 0.012, lp=0.18)
        up = lambda a, b: tone(a * 0.7, b * 0.8, 0.12, 'tri', 0.002, 0.04, lp=0.4)
        dn = lambda a, b: tone(a * 0.8, b * 0.7, 0.12, 'tri', 0.002, 0.04, lp=0.4)
        base = 1000
    f = base
    out = {
        'focus_01': (tick(f), 0.45), 'focus_02': (tick(f * 1.06), 0.45),
        'select_01': (up(f * 0.66, f), 0.7), 'open_01': (up(f * 0.5, f * 0.75), 0.7),
        'back_01': (dn(f * 0.75, f * 0.5), 0.6), 'modal_open_01': (up(f * 0.6, f * 0.9), 0.55),
        'modal_close_01': (dn(f * 0.9, f * 0.6), 0.5), 'tab_01': (tick(f * 0.8), 0.5),
        'toggle_01': (tick(f * 1.2), 0.5), 'toggle_02': (tick(f * 0.9), 0.5), 'toggle_03': (tick(f * 1.35), 0.5),
        'slider_01': (tick(f * 0.9), 0.35), 'slider_02': (tick(f), 0.35), 'slider_03': (tick(f * 1.12), 0.35),
        'error_01': (mix(dn(f * 0.45, f * 0.4), dn(f * 0.42, f * 0.36), gap=0.12), 0.65),
        'notify_01': (up(f * 0.75, f * 1.12), 0.6), 'saved_01': (up(f * 0.84, f * 1.26), 0.6),
        'launch_01': (mix(up(f * 0.5, f * 0.75), up(f * 0.75, f * 1.0), gap=0.12), 0.75),
        'resume_01': (up(f * 0.75, f * 0.84), 0.6),
        'welcome_01': (mix(up(f * 0.5, f * 0.63), up(f * 0.75, f), up(f, f * 1.5), gap=0.16), 0.75),
    }
    return out
for name in ['ps4', 'xmb', 'xbox', 'nswitch', 'steam']:
    d = os.path.join(root, 'assets/audio/sfx', name); os.makedirs(d, exist_ok=True)
    for cue, (s, g) in theme(name).items():
        save(os.path.join(d, cue + '.wav'), s, g)
    print(name, len(os.listdir(d)), 'files')
