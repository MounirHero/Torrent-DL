// ppweb b52: the web APIs browser games need beyond the DOM - Web Audio (complete interfaces, a running clock; the
// sound itself comes when the native mixer is wired: __N.audio), the Gamepad API (standard mapping, fed by
// __N.gamepads() from the console's controller), createImageBitmap.
(function () {
  const G = globalThis;
  const now = () => (G.performance && performance.now ? performance.now() : Date.now());
  // ---------------------------------------------------------------- Web Audio
  const WA = () => { const NN = G.__N; return NN && NN.webaudio ? NN.webaudio : null; };
  let bufSeq = 0, voiceSeq = 0;
  const live = new Map();   // voice id -> source node (for gain refresh and onended)
  let refreshT = null;
  // the gain and pan a source reaches the destination with: every path through gain / panner nodes, summed
  function route(node, ctx) {
    let L = 0, R = 0;
    const walk = (n, g, pan, depth) => {
      if (depth > 32) return;
      if (n === ctx.destination) { const a = (Math.max(-1, Math.min(1, pan)) + 1) * Math.PI / 4; L += g * Math.cos(a) * Math.SQRT2; R += g * Math.sin(a) * Math.SQRT2; return; }
      let g2 = g, p2 = pan;
      if (n instanceof GainNode) g2 *= n.gain.value;
      else if (n instanceof StereoPannerNode) p2 = n.pan.value;
      else if (n instanceof PannerNode) { const r = n._spatial(ctx.listener); g2 *= r.gain; p2 = r.pan; }
      for (const o of n._out) walk(o, g2, p2, depth + 1);
    };
    for (const o of node._out) walk(o, 1, 0, 0);
    return [L, R];
  }
  function refresh() {
    const w = WA(); if (!w) return;
    for (const id of w('ended')) { const src = live.get(id); live.delete(id); if (src) { src._playing = false; src.dispatchEvent({ type: 'ended' }); } }
    for (const [id, src] of live) { const [l, r] = route(src, src.context); const rate = src.playbackRate ? src.playbackRate.value : 0; const f = src.frequency ? src.frequency.value : 0;
      if (l !== src._gl || r !== src._gr || rate !== src._rate || f !== src._f) { src._gl = l; src._gr = r; src._rate = rate; src._f = f; w('set', id, l, r, rate || 1, f || 440); } }
    if (live.size === 0 && refreshT) { clearInterval(refreshT); refreshT = null; }
  }
  const OSC = { sine: 1, square: 2, sawtooth: 3, triangle: 4, custom: 1 };
  class AudioParam {
    constructor(v, min, max) { this._v = v; this.defaultValue = v; this.minValue = min === undefined ? -3.4e38 : min; this.maxValue = max === undefined ? 3.4e38 : max; this.automationRate = 'a-rate'; }
    get value() { return this._v; } set value(x) { this._v = +x; }
    setValueAtTime(v) { this._v = +v; return this; } linearRampToValueAtTime(v) { this._v = +v; return this; } exponentialRampToValueAtTime(v) { this._v = +v; return this; }
    setTargetAtTime(v) { this._v = +v; return this; } setValueCurveAtTime(c) { if (c && c.length) this._v = +c[c.length - 1]; return this; }
    cancelScheduledValues() { return this; } cancelAndHoldAtTime() { return this; }
  }
  class EventTargetLite { constructor() { this._l = {}; } addEventListener(t, f) { (this._l[t] = this._l[t] || []).push(f); } removeEventListener(t, f) { const l = this._l[t]; if (l) this._l[t] = l.filter(x => x !== f); }
    dispatchEvent(e) { e.target = this; for (const f of (this._l[e.type] || []).slice()) f.call(this, e); const h = this['on' + e.type]; if (typeof h === 'function') h.call(this, e); return true; } }
  class AudioNode extends EventTargetLite {
    constructor(ctx, ins, outs) { super(); this.context = ctx; this.numberOfInputs = ins; this.numberOfOutputs = outs; this.channelCount = 2; this.channelCountMode = 'max'; this.channelInterpretation = 'speakers'; this._out = []; }
    connect(d) { if (d && this._out.indexOf(d) < 0) this._out.push(d); return d; }   // connections are a set (connecting twice: no-op)
    disconnect(d) { this._out = d ? this._out.filter(x => x !== d) : []; }
  }
  class AudioBuffer {
    constructor(o) { this.numberOfChannels = o.numberOfChannels || 1; this.length = o.length | 0; this.sampleRate = o.sampleRate || 48000; this.duration = this.length / this.sampleRate; this._ch = []; for (let i = 0; i < this.numberOfChannels; i++) this._ch.push(new Float32Array(this.length)); }
    getChannelData(i) { this._nid = 0; return this._ch[i]; }   // (the page may change the samples: registered again at the next start)
    _register() { const w = WA(); if (!w || this._nid) return; this._nid = ++bufSeq; w('buffer', this._nid, this.sampleRate, this._ch[0], this._ch[1] || this._ch[0]); } copyFromChannel(d, i, o) { d.set(this._ch[i].subarray(o || 0, (o || 0) + d.length)); } copyToChannel(s2, i, o) { this._ch[i].set(s2, o || 0); }
  }
  class AudioScheduledSourceNode extends AudioNode {
    constructor(ctx) { super(ctx, 0, 1); this._t = null; this.onended = null; }
    start(when, offset, duration) {
      const c = this.context; this._started = true;
      const w = WA();
      const delay = Math.max(0, (when || 0) - c.currentTime);
      if (w && c.state !== 'closed') {   // a native voice: the mixer plays it; its end comes back through refresh()
        const id = ++voiceSeq; this._vid = id;
        const [l, r] = route(this, c); this._gl = l; this._gr = r;
        let ok = false;
        if (this instanceof AudioBufferSourceNode) { const b = this.buffer; if (b) { b._register(); ok = w('play', id, b._nid, 0, 0, delay, offset || 0, l, r, this.loop ? 1 : 0, this.loopStart, this.loopEnd || b.duration, this.playbackRate.value); } }
        else if (this instanceof OscillatorNode) ok = w('play', id, 0, OSC[this.type] || 1, this.frequency.value, delay, 0, l, r, 0, 0, 0, 1);
        if (ok) { live.set(id, this); this._playing = true; if (!refreshT) refreshT = setInterval(refresh, 30); if (duration !== undefined) w('stop', id, delay + duration); return; }
      }
      const dur = this._duration();
      if (dur !== Infinity) { const ms = Math.max(0, (delay + dur) * 1000); this._t = setTimeout(() => { this._t = null; this.dispatchEvent({ type: 'ended' }); }, ms); }
    }
    stop(when) {
      const w = WA();
      if (this._vid && live.has(this._vid) && w) { w('stop', this._vid, Math.max(0, (when || 0) - this.context.currentTime)); return; }
      if (this._t) { clearTimeout(this._t); this._t = null; } if (this._started) { this._started = false; setTimeout(() => this.dispatchEvent({ type: 'ended' }), 0); }
    }
    _duration() { return Infinity; }
  }
  class AudioBufferSourceNode extends AudioScheduledSourceNode {
    constructor(ctx, o) { super(ctx); this.buffer = (o && o.buffer) || null; this.loop = false; this.loopStart = 0; this.loopEnd = 0; this.playbackRate = new AudioParam(1); this.detune = new AudioParam(0); }
    _duration() { return this.loop || !this.buffer ? Infinity : this.buffer.duration / Math.max(0.01, this.playbackRate.value); }
  }
  class OscillatorNode extends AudioScheduledSourceNode { constructor(ctx) { super(ctx); this.type = 'sine'; this.frequency = new AudioParam(440); this.detune = new AudioParam(0); } setPeriodicWave() {} }
  class ConstantSourceNode extends AudioScheduledSourceNode { constructor(ctx) { super(ctx); this.offset = new AudioParam(1); } }
  class GainNode extends AudioNode { constructor(ctx) { super(ctx, 1, 1); this.gain = new AudioParam(1); } }
  class DelayNode extends AudioNode { constructor(ctx) { super(ctx, 1, 1); this.delayTime = new AudioParam(0, 0, 180); } }
  class BiquadFilterNode extends AudioNode { constructor(ctx) { super(ctx, 1, 1); this.type = 'lowpass'; this.frequency = new AudioParam(350); this.Q = new AudioParam(1); this.gain = new AudioParam(0); this.detune = new AudioParam(0); } getFrequencyResponse() {} }
  class StereoPannerNode extends AudioNode { constructor(ctx) { super(ctx, 1, 1); this.pan = new AudioParam(0, -1, 1); } }
  class PannerNode extends AudioNode {
    constructor(ctx) { super(ctx, 1, 1); this.panningModel = 'equalpower'; this.distanceModel = 'inverse'; this.refDistance = 1; this.maxDistance = 10000; this.rolloffFactor = 1; this.coneInnerAngle = 360; this.coneOuterAngle = 360; this.coneOuterGain = 0;
      for (const k of ['positionX', 'positionY', 'positionZ', 'orientationX', 'orientationY', 'orientationZ']) this[k] = new AudioParam(k === 'orientationX' ? 1 : 0); }
    setPosition(x, y, z) { this.positionX.value = x; this.positionY.value = y; this.positionZ.value = z; } setOrientation(x, y, z) { this.orientationX.value = x; this.orientationY.value = y; this.orientationZ.value = z; }
    // distance attenuation (Web Audio 1.0 6.23: linear / inverse / exponential) and the left-right pan towards the listener
    _spatial(L) {
      const dx = this.positionX.value - L.positionX.value, dy = this.positionY.value - L.positionY.value, dz = this.positionZ.value - L.positionZ.value;
      const d = Math.hypot(dx, dy, dz), ref = this.refDistance, mx = this.maxDistance, ro = this.rolloffFactor;
      let g;
      if (this.distanceModel === 'linear') { const dc = Math.max(ref, Math.min(d, mx)); g = mx > ref ? 1 - ro * (dc - ref) / (mx - ref) : 1; }
      else if (this.distanceModel === 'exponential') g = Math.pow(Math.max(d, ref) / ref, -ro);
      else g = ref / (ref + ro * (Math.max(d, ref) - ref));
      // right = forward x up
      const fx = L.forwardX.value, fy = L.forwardY.value, fz = L.forwardZ.value, ux = L.upX.value, uy = L.upY.value, uz = L.upZ.value;
      let rx = fy * uz - fz * uy, ry = fz * ux - fx * uz, rz = fx * uy - fy * ux; const rl = Math.hypot(rx, ry, rz) || 1; rx /= rl; ry /= rl; rz /= rl;
      const pan = d > 1e-6 ? (dx * rx + dy * ry + dz * rz) / d : 0;
      return { gain: Math.max(0, g), pan };
    }
  }
  class DynamicsCompressorNode extends AudioNode { constructor(ctx) { super(ctx, 1, 1); this.threshold = new AudioParam(-24); this.knee = new AudioParam(30); this.ratio = new AudioParam(12); this.attack = new AudioParam(0.003); this.release = new AudioParam(0.25); this.reduction = 0; } }
  class ConvolverNode extends AudioNode { constructor(ctx) { super(ctx, 1, 1); this.buffer = null; this.normalize = true; } }
  class WaveShaperNode extends AudioNode { constructor(ctx) { super(ctx, 1, 1); this.curve = null; this.oversample = 'none'; } }
  class AnalyserNode extends AudioNode { constructor(ctx) { super(ctx, 1, 1); this.fftSize = 2048; this.frequencyBinCount = 1024; this.minDecibels = -100; this.maxDecibels = -30; this.smoothingTimeConstant = 0.8; }
    getFloatFrequencyData(a) { a.fill(-100); } getByteFrequencyData(a) { a.fill(0); } getFloatTimeDomainData(a) { a.fill(0); } getByteTimeDomainData(a) { a.fill(128); } }
  class ChannelSplitterNode extends AudioNode {} class ChannelMergerNode extends AudioNode {}
  class MediaElementAudioSourceNode extends AudioNode { constructor(ctx, o) { super(ctx, 0, 1); this.mediaElement = o && o.mediaElement; } }
  class AudioListener { constructor() { for (const k of ['positionX', 'positionY', 'positionZ', 'forwardX', 'forwardY', 'forwardZ', 'upX', 'upY', 'upZ']) this[k] = new AudioParam(k === 'forwardZ' ? -1 : k === 'upY' ? 1 : 0); }
    setPosition(x, y, z) { this.positionX.value = x; this.positionY.value = y; this.positionZ.value = z; } setOrientation(fx, fy, fz, ux, uy, uz) { this.forwardX.value = fx; this.forwardY.value = fy; this.forwardZ.value = fz; this.upX.value = ux; this.upY.value = uy; this.upZ.value = uz; } }
  class BaseAudioContext extends EventTargetLite {
    constructor(o) { super(); this.sampleRate = (o && o.sampleRate) || 48000; this._t0 = now(); this.state = 'running'; this.listener = new AudioListener(); this.destination = new AudioNode(this, 1, 0); this.destination.maxChannelCount = 2; this.onstatechange = null; this.baseLatency = 0.01; this.outputLatency = 0.02; }
    get currentTime() { return this.state === 'running' ? (now() - this._t0) / 1000 : this._frozen || 0; }
    createGain() { return new GainNode(this); } createBufferSource() { return new AudioBufferSourceNode(this); } createOscillator() { return new OscillatorNode(this); }
    createConstantSource() { return new ConstantSourceNode(this); } createDelay() { return new DelayNode(this); } createBiquadFilter() { return new BiquadFilterNode(this); }
    createStereoPanner() { return new StereoPannerNode(this); } createPanner() { return new PannerNode(this); } createDynamicsCompressor() { return new DynamicsCompressorNode(this); }
    createConvolver() { return new ConvolverNode(this); } createWaveShaper() { return new WaveShaperNode(this); } createAnalyser() { return new AnalyserNode(this); }
    createChannelSplitter() { return new ChannelSplitterNode(this, 1, 6); } createChannelMerger() { return new ChannelMergerNode(this, 6, 1); }
    createMediaElementSource(el) { return new MediaElementAudioSourceNode(this, { mediaElement: el }); } createPeriodicWave() { return {}; } createScriptProcessor() { return new AudioNode(this, 1, 1); }
    createBuffer(ch, len, rate) { return new AudioBuffer({ numberOfChannels: ch, length: len, sampleRate: rate }); }
    decodeAudioData(data, ok, fail) {
      // the native decoder (PS Play's media stack) when wired; meanwhile a silent buffer of the right duration estimate
      const p = new Promise((res) => {
        let secs = 1;
        if (data && data.byteLength) secs = Math.max(0.05, Math.min(600, data.byteLength / 16000));   // ~128 kbit/s
        const w = WA(); const r = w && data ? w('decode', data) : null;
        if (r) { const b = new AudioBuffer({ numberOfChannels: r.channels, length: r.length, sampleRate: r.rate }); b._ch = r.data; res(b); return; }
        res(new AudioBuffer({ numberOfChannels: 2, length: Math.round(secs * this.sampleRate), sampleRate: this.sampleRate }));
      });
      if (ok) p.then(ok, fail);
      return p;
    }
    resume() { if (this.state !== 'running') { this._t0 = now() - (this._frozen || 0) * 1000; this.state = 'running'; this.dispatchEvent({ type: 'statechange' }); } return Promise.resolve(); }
    suspend() { if (this.state === 'running') { this._frozen = this.currentTime; this.state = 'suspended'; this.dispatchEvent({ type: 'statechange' }); } return Promise.resolve(); }
    close() { this.state = 'closed'; this.dispatchEvent({ type: 'statechange' }); return Promise.resolve(); }
  }
  class AudioContext extends BaseAudioContext { getOutputTimestamp() { return { contextTime: this.currentTime, performanceTime: now() }; } }
  class OfflineAudioContext extends BaseAudioContext { constructor(ch, len, rate) { super({ sampleRate: rate }); this.length = len; } startRendering() { return Promise.resolve(new AudioBuffer({ numberOfChannels: 2, length: this.length, sampleRate: this.sampleRate })); } }
  Object.assign(G, { AudioContext, webkitAudioContext: AudioContext, OfflineAudioContext, BaseAudioContext, AudioNode, AudioParam, AudioBuffer, AudioBufferSourceNode, OscillatorNode, GainNode,
    DelayNode, BiquadFilterNode, StereoPannerNode, PannerNode, DynamicsCompressorNode, ConvolverNode, WaveShaperNode, AnalyserNode, AudioListener, ConstantSourceNode });
  // ---------------------------------------------------------------- Gamepad API (standard mapping)
  class GamepadButton { constructor(p, v) { this.pressed = !!p; this.touched = !!p; this.value = v === undefined ? (p ? 1 : 0) : v; } }
  let pads = [null, null, null, null], connected = [false, false, false, false];
  const poll = () => {
    const NN = G.__N || G.N; const st = NN && NN.gamepads ? NN.gamepads() : null;   // [{ buttons: [17 values 0..1], axes: [4 values -1..1] }]
    for (let i = 0; i < 4; i++) {
      const s2 = st && st[i];
      if (!s2) { if (connected[i]) { connected[i] = false; const old = pads[i]; pads[i] = null; if (G.dispatchEvent && G.Event) { const e = new Event('gamepaddisconnected'); e.gamepad = old; G.dispatchEvent(e); } } continue; }
      const pad = { id: 'DualSense Wireless Controller (STANDARD GAMEPAD)', index: i, connected: true, mapping: 'standard', timestamp: now(),
        buttons: s2.buttons.map(v => new GamepadButton(v > 0.5, v)), axes: s2.axes.slice(), vibrationActuator: { playEffect() { return Promise.resolve('complete'); }, reset() { return Promise.resolve('complete'); } } };
      pads[i] = pad;
      if (!connected[i]) { connected[i] = true; if (G.dispatchEvent && G.Event) { const e = new Event('gamepadconnected'); e.gamepad = pad; G.dispatchEvent(e); } }
    }
    return pads.slice();
  };
  if (G.navigator) G.navigator.getGamepads = poll; else G.navigator = { getGamepads: poll };
  G.Gamepad = function Gamepad() {}; G.GamepadButton = GamepadButton;
  // ---------------------------------------------------------------- createImageBitmap (images / canvases / ImageData as they are)
  if (!G.createImageBitmap) G.createImageBitmap = (src) => Promise.resolve(src && src.__ppimg ? src : src);
})();
