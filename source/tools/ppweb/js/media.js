// ppweb: <video> / <audio> in the page (b51) - HTMLMediaElement (play / pause / currentTime / duration / volume / muted
// / playbackRate / buffered / events) and Media Source Extensions (MediaSource, SourceBuffer appendBuffer / remove /
// buffered / updateend, isTypeSupported, URL.createObjectURL). The decoding is ppweb_media.cpp (__N.av); a timer polls
// its state while the element plays and fires timeupdate / playing / ended / loadedmetadata like a browser.
(function () {
  const G = globalThis;
  const A = (...a) => G.__N.av(...a);
  class TimeRanges { constructor(r) { this._r = r; } get length() { return this._r.length; } start(i) { return this._r[i][0]; } end(i) { return this._r[i][1]; } }
  // what we decode: H.264 / HEVC / VP8 / VP9 / AV1 video, AAC / Opus / MP3 audio, in MP4 / WebM / MPEG-TS
  const TYPES = /^(video|audio)\/(mp4|webm|mp2t|mpeg|ogg|x-matroska)/i;
  const CODECS = /avc1|avc3|hev1|hvc1|vp8|vp9|vp09|av01|mp4a|opus|vorbis|mp3|flac/i;
  const supported = (t) => { t = String(t || ''); if (!TYPES.test(t)) return false; const m = /codecs\s*=\s*"?([^";]*)/i.exec(t); return !m || m[1].split(',').every((c) => CODECS.test(c.trim())); };
  const urls = new Map();   // blob: URL -> MediaSource
  let urlSeq = 1;
  const ev = (t, type, extra) => { const e = new G.Event(type, { bubbles: false }); if (extra) Object.assign(e, extra); try { t.dispatchEvent(e); } catch (x) {} const h = t['on' + type]; if (typeof h === 'function' && !(t instanceof G.Node)) try { h.call(t, e); } catch (x) {} };
  class Target { constructor() { this._l = {}; } addEventListener(t, f) { (this._l[t] = this._l[t] || []).push(f); } removeEventListener(t, f) { if (this._l[t]) this._l[t] = this._l[t].filter((x) => x !== f); }
    dispatchEvent(e) { for (const f of (this._l[e.type] || []).slice()) try { f.call(this, e); } catch (x) { console.log('media ' + e.type, x); } return true; } }
  class SourceBuffer extends Target {
    constructor(ms, type) { super(); this._ms = ms; this.type = type; this.updating = false; this.mode = 'segments'; this.timestampOffset = 0; this.appendWindowStart = 0; this.appendWindowEnd = Infinity;
      this._src = -1; this._queue = []; this.onupdatestart = this.onupdate = this.onupdateend = this.onerror = this.onabort = null; this._end = 0; this._start = 0; }
    _attach() { if (this._src < 0 && this._ms._pid) { this._src = A('source', this._ms._pid); for (const q of this._queue) A('append', this._ms._pid, this._src, q); this._queue = []; } }
    appendBuffer(data) {
      if (this.updating) throw new G.DOMException('SourceBuffer is updating', 'InvalidStateError');
      this.updating = true; ev(this, 'updatestart');
      const buf = data instanceof ArrayBuffer ? data : data.buffer.slice(data.byteOffset, data.byteOffset + data.byteLength);
      G.setTimeout(() => {
        if (this._src >= 0) A('append', this._ms._pid, this._src, buf); else this._queue.push(buf);
        this.updating = false; ev(this, 'update'); ev(this, 'updateend');
        this._ms._poke();
      }, 0);
    }
    remove(a, b) { this.updating = true; ev(this, 'updatestart'); G.setTimeout(() => { if (this._src >= 0) A('remove', this._ms._pid, this._src, +a, +b); this.updating = false; ev(this, 'update'); ev(this, 'updateend'); }, 0); }
    abort() { this.updating = false; ev(this, 'abort'); }
    changeType(t) { this.type = t; }
    // b52: the time ranges the native frame store really holds
    get buffered() { return new TimeRanges(this._src >= 0 && this._ms._pid ? (A('ranges', this._ms._pid, this._src) || []) : []); }
  }
  class SourceBufferList extends Target { constructor() { super(); this._a = []; } get length() { return this._a.length; } item(i) { return this._a[i]; } [Symbol.iterator]() { return this._a[Symbol.iterator](); } }
  class MediaSource extends Target {
    constructor() { super(); this.readyState = 'closed'; this._dur = NaN; this.sourceBuffers = new SourceBufferList(); this.activeSourceBuffers = this.sourceBuffers; this._pid = 0; this._el = null;
      this.onsourceopen = this.onsourceended = this.onsourceclose = null; }
    static isTypeSupported(t) { return supported(t); }
    get duration() { return this._dur; } set duration(v) { this._dur = +v; if (this._el) ev(this._el, 'durationchange'); }
    addSourceBuffer(type) { if (!supported(type)) throw new G.DOMException('Unsupported type ' + type, 'NotSupportedError'); const sb = new SourceBuffer(this, type); this.sourceBuffers._a.push(sb); sb._attach(); return sb; }
    removeSourceBuffer(sb) { this.sourceBuffers._a = this.sourceBuffers._a.filter((x) => x !== sb); }
    endOfStream() { this.readyState = 'ended'; for (const sb of this.sourceBuffers._a) if (sb._src >= 0) A('end', this._pid, sb._src); ev(this, 'sourceended'); }
    setLiveSeekableRange() {} clearLiveSeekableRange() {}
    _open(el) { this._el = el; this._pid = A('open', ''); this.readyState = 'open'; for (const sb of this.sourceBuffers._a) sb._attach(); G.setTimeout(() => ev(this, 'sourceopen'), 0); return this._pid; }
    _poke() { if (this._el && this._el.__ppm) this._el.__ppm.poll(); }
  }
  MediaSource.canConstructInDedicatedWorker = false;
  const origCreate = G.URL.createObjectURL;
  G.URL.createObjectURL = (o) => { if (o instanceof MediaSource) { const u = 'blob:ppweb-mse/' + (urlSeq++); urls.set(u, o); return u; } return origCreate ? origCreate(o) : 'blob:ppweb/' + (urlSeq++); };
  G.URL.revokeObjectURL = (u) => { urls.delete(String(u)); };
  G.MediaSource = MediaSource; G.ManagedMediaSource = MediaSource; G.SourceBuffer = SourceBuffer; G.TimeRanges = TimeRanges;
  // ---- the element side
  class Ctl {
    constructor(el) { this.el = el; this.pid = 0; this.t = 0; this.dur = NaN; this.paused = true; this.ended = false; this.vw = 0; this.vh = 0; this.meta = false; this.timer = 0; this.rate = 1; this.vol = 1; this.muted = !!el.hasAttribute('muted'); this.lastTU = 0; this.ready = 0; }
    attach() {
      const el = this.el;
      if (this.pid) { A('close', this.pid); this.pid = 0; }
      let src = el.getAttribute('src') || '';
      if (!src) { const s = el.querySelector && Array.from(el.querySelectorAll('source')).find((x) => x.getAttribute('src') && (!x.getAttribute('type') || supported(x.getAttribute('type')))); if (s) src = s.getAttribute('src'); }
      if (!src) return false;
      const ms = urls.get(src);
      if (ms) { this.ms = ms; this.pid = ms._open(el); }
      else { let u = src; try { u = new URL(src, G.location.href).href; } catch (e) {} this.pid = A('open', u); }
      this.meta = false; this.ended = false; this.t = 0;
      el.__ppinternal = true; el.setAttribute('data-ppvideo', String(this.pid)); el.__ppinternal = false;
      ev(el, 'loadstart');
      this.watch();
      return true;
    }
    watch() { if (!this.timer) this.timer = G.setInterval(() => this.poll(), 200); }
    poll() {
      if (!this.pid) return;
      const s = A('state', this.pid); if (!s) return;
      const el = this.el;
      if ((s.f & 32) && !this.err) { this.err = s.err; ev(el, 'error'); }
      if ((s.f & 1) && !this.meta) { this.meta = true; this.vw = s.w; this.vh = s.h; this.dur = s.dur || this.dur; this.ready = 4; ev(el, 'loadedmetadata'); ev(el, 'durationchange'); ev(el, 'loadeddata'); ev(el, 'canplay'); ev(el, 'canplaythrough');
        }
      if (this.meta && s.w && (s.w !== this.vw || s.h !== this.vh)) { this.vw = s.w; this.vh = s.h; ev(el, 'resize'); }   // b52: a quality switch
      if (s.dur && Math.abs((this.dur || 0) - s.dur) > 0.5) { this.dur = s.dur; ev(el, 'durationchange'); }
      const moved = Math.abs(s.t - this.t) > 0.01; this.t = s.t;
      if (moved && !this.paused) { const n = Date.now(); if (n - this.lastTU >= 240) { this.lastTU = n; ev(el, 'timeupdate'); } }
      if ((s.f & 2) && !this.ended) {
        this.ended = true;
        if (el.hasAttribute('loop')) { this.ended = false; A('seek', this.pid, 0); A('play', this.pid); ev(el, 'seeked'); }
        else { this.paused = true; this.setPlaying(false); ev(el, 'pause'); ev(el, 'ended'); }
      }
      if (s.f & 16) G.__ppMarkDirty && G.__ppMarkDirty();
    }
    setPlaying(on) { this.el.__ppinternal = true; if (on) this.el.setAttribute('data-ppplaying', ''); else this.el.removeAttribute('data-ppplaying'); this.el.__ppinternal = false; }
  }
  const ctl = (el) => el.__ppm || (el.__ppm = new Ctl(el));
  G.__ppMediaInstall = (proto) => {
    proto.play = function () {
      const c = ctl(this);
      if (!c.pid && !c.attach()) return Promise.reject(new G.DOMException('No source', 'NotSupportedError'));
      A('volume', c.pid, c.vol, c.muted ? 1 : 0); A('play', c.pid);
      const was = c.paused; c.paused = false; c.ended = false; c.setPlaying(true); c.watch();
      if (was) { ev(this, 'play'); G.setTimeout(() => ev(this, 'playing'), 0); }
      return Promise.resolve();
    };
    proto.pause = function () { const c = ctl(this); if (c.pid) A('pause', c.pid); if (!c.paused) { c.paused = true; c.setPlaying(false); ev(this, 'pause'); } };
    proto.load = function () { const c = ctl(this); c.attach(); };
    proto.canPlayType = (t) => (supported(t) ? 'probably' : '');
    proto.fastSeek = function (t) { this.currentTime = t; };
    proto.addTextTrack = () => ({ addCue() {}, removeCue() {}, mode: 'hidden', cues: [] });
    proto.captureStream = () => null;
    const P = (k, get, set) => { try { Object.defineProperty(proto, k, { get, set: set || function () {}, configurable: true }); } catch (e) {} };
    P('currentTime', function () { return ctl(this).t; }, function (v) { const c = ctl(this); v = Math.max(0, +v || 0); if (!c.pid) c.attach(); if (c.pid) { ev(this, 'seeking'); A('seek', c.pid, v); c.t = v; G.setTimeout(() => { ev(this, 'seeked'); ev(this, 'timeupdate'); }, 0); } });
    P('duration', function () { const c = ctl(this); return c.dur > 0 ? c.dur : NaN; });
    P('paused', function () { return ctl(this).paused; });
    P('ended', function () { return ctl(this).ended; });
    P('seeking', function () { return false; });
    P('readyState', function () { return ctl(this).ready; });
    P('networkState', function () { return ctl(this).pid ? 2 : 0; });
    P('videoWidth', function () { return ctl(this).vw; }); P('videoHeight', function () { return ctl(this).vh; });
    P('volume', function () { return ctl(this).vol; }, function (v) { const c = ctl(this); c.vol = Math.max(0, Math.min(1, +v)); if (c.pid) A('volume', c.pid, c.vol, c.muted ? 1 : 0); ev(this, 'volumechange'); });
    P('muted', function () { return ctl(this).muted; }, function (v) { const c = ctl(this); c.muted = !!v; if (c.pid) A('volume', c.pid, c.vol, c.muted ? 1 : 0); ev(this, 'volumechange'); });
    P('defaultMuted', function () { return this.hasAttribute('muted'); });
    P('playbackRate', function () { return ctl(this).rate; }, function (v) { const c = ctl(this); c.rate = +v || 1; if (c.pid) A('rate', c.pid, c.rate); ev(this, 'ratechange'); });
    P('defaultPlaybackRate', function () { return 1; });
    P('buffered', function () {
      const c = ctl(this);
      const ms = c.ms || (this.__ppms || null);
      if (ms && ms.sourceBuffers && ms.sourceBuffers.length) {   // MSE: the intersection of every SourceBuffer's ranges
        let acc = null;
        for (const sb of ms.sourceBuffers._a) {
          const r = sb._src >= 0 && ms._pid ? (A('ranges', ms._pid, sb._src) || []) : [];
          if (acc === null) { acc = r; continue; }
          const out = []; for (const x of acc) for (const y of r) { const a = Math.max(x[0], y[0]), b = Math.min(x[1], y[1]); if (b > a) out.push([a, b]); }
          acc = out;
        }
        return new TimeRanges(acc || []);
      }
      const s = c.pid ? A('state', c.pid) : null; return new TimeRanges(s && s.buf > 0 ? [[0, s.buf]] : []);
    });
    P('seekable', function () { const c = ctl(this); return new TimeRanges(c.dur > 0 ? [[0, c.dur]] : []); });
    P('played', function () { return new TimeRanges([]); });
    P('error', function () { const c = ctl(this); return c.err ? { code: 4, message: c.err } : null; });
    P('currentSrc', function () { return this.getAttribute('src') || ''; });
    P('src', function () { return this.getAttribute('src') || ''; }, function (v) { this.setAttribute('src', String(v)); const c = ctl(this); if (c.pid) { A('close', c.pid); c.pid = 0; } c.paused = true; c.setPlaying(false); if (v) c.attach(); });
    P('srcObject', function () { return null; }, function () {});
    P('autoplay', function () { return this.hasAttribute('autoplay'); }, function (v) { if (v) this.setAttribute('autoplay', ''); else this.removeAttribute('autoplay'); });
    P('loop', function () { return this.hasAttribute('loop'); }, function (v) { if (v) this.setAttribute('loop', ''); else this.removeAttribute('loop'); });
    P('controls', function () { return this.hasAttribute('controls'); }, function (v) { if (v) this.setAttribute('controls', ''); else this.removeAttribute('controls'); });
    P('textTracks', function () { return Object.assign([], { addEventListener() {}, removeEventListener() {}, getTrackById: () => null }); });
    P('audioTracks', function () { return Object.assign([], { addEventListener() {}, removeEventListener() {} }); });
    P('videoTracks', function () { return Object.assign([], { addEventListener() {}, removeEventListener() {} }); });
    for (const [k, v] of Object.entries({ HAVE_NOTHING: 0, HAVE_METADATA: 1, HAVE_CURRENT_DATA: 2, HAVE_FUTURE_DATA: 3, HAVE_ENOUGH_DATA: 4, NETWORK_EMPTY: 0, NETWORK_IDLE: 1, NETWORK_LOADING: 2, NETWORK_NO_SOURCE: 3 })) proto[k] = v;
  };
  G.__ppMediaCloseAll = () => {};
})();
