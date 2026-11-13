// ppweb: CanvasRenderingContext2D (b51) - the state (styles, line, text, alpha, transform, save / restore) lives here,
// the drawing in ppweb_canvas.cpp (Cairo) through __N.cv(id, op, numbers, s1, s2). Colours are parsed here (CSS names,
// #rgb[a], #rrggbb[aa], rgb[a](), hsl[a]()); gradients become a spec string; every draw marks the page dirty.
(function () {
  const G = globalThis;
  const NAMED = { black: '000000', white: 'ffffff', red: 'ff0000', green: '008000', lime: '00ff00', blue: '0000ff', yellow: 'ffff00', cyan: '00ffff', aqua: '00ffff', magenta: 'ff00ff',
    fuchsia: 'ff00ff', gray: '808080', grey: '808080', silver: 'c0c0c0', maroon: '800000', olive: '808000', purple: '800080', teal: '008080', navy: '000080', orange: 'ffa500',
    pink: 'ffc0cb', brown: 'a52a2a', gold: 'ffd700', indigo: '4b0082', violet: 'ee82ee', coral: 'ff7f50', crimson: 'dc143c', darkgray: 'a9a9a9', lightgray: 'd3d3d3',
    darkblue: '00008b', darkgreen: '006400', darkred: '8b0000', lightblue: 'add8e6', lightgreen: '90ee90', steelblue: '4682b4', tomato: 'ff6347', skyblue: '87ceeb',
    salmon: 'fa8072', khaki: 'f0e68c', orchid: 'da70d6', tan: 'd2b48c', turquoise: '40e0d0', slategray: '708090', whitesmoke: 'f5f5f5', beige: 'f5f5dc', ivory: 'fffff0' };
  function parseColor(s) {
    if (s && typeof s === 'object') return null;
    s = String(s || '').trim().toLowerCase();
    if (s === 'transparent') return [0, 0, 0, 0];
    if (NAMED[s]) s = '#' + NAMED[s];
    let m;
    if (s[0] === '#') { let h = s.slice(1); if (h.length === 3 || h.length === 4) h = h.split('').map((c) => c + c).join('');
      const n = parseInt(h.slice(0, 6), 16); return [(n >> 16 & 255) / 255, (n >> 8 & 255) / 255, (n & 255) / 255, h.length === 8 ? parseInt(h.slice(6), 16) / 255 : 1]; }
    if ((m = /^rgba?\(([^)]*)\)/.exec(s))) { const p = m[1].split(/[\s,/]+/).filter(Boolean); const f = (v, k) => (v.endsWith('%') ? parseFloat(v) / 100 : parseFloat(v) / k);
      return [f(p[0], 255), f(p[1], 255), f(p[2], 255), p[3] !== undefined ? f(p[3], 1) : 1]; }
    if ((m = /^hsla?\(([^)]*)\)/.exec(s))) { const p = m[1].split(/[\s,/]+/).filter(Boolean); const h = (parseFloat(p[0]) % 360 + 360) % 360 / 360, sa = parseFloat(p[1]) / 100, l = parseFloat(p[2]) / 100;
      const q = l < 0.5 ? l * (1 + sa) : l + sa - l * sa, pp = 2 * l - q; const t = (x) => { x = (x + 1) % 1; return x < 1 / 6 ? pp + (q - pp) * 6 * x : x < 1 / 2 ? q : x < 2 / 3 ? pp + (q - pp) * (2 / 3 - x) * 6 : pp; };
      return [t(h + 1 / 3), t(h), t(h - 1 / 3), p[3] !== undefined ? (p[3].endsWith('%') ? parseFloat(p[3]) / 100 : parseFloat(p[3])) : 1]; }
    return [0, 0, 0, 1];
  }
  class CanvasGradient {
    constructor(kind, a) { this._k = kind; this._a = a; this._s = []; }
    addColorStop(o, c) { const v = parseColor(c) || [0, 0, 0, 1]; this._s.push([+o, v]); }
    _spec(alpha) { return this._k + ' ' + this._a.join(' ') + this._s.sort((x, y) => x[0] - y[0]).map(([o, v]) => '|' + o + ' ' + v[0] + ' ' + v[1] + ' ' + v[2] + ' ' + v[3] * alpha).join(''); }
  }
  class CanvasPattern { constructor(img) { this._img = img; } setTransform() {} }
  const mul = (m, n) => [m[0] * n[0] + m[2] * n[1], m[1] * n[0] + m[3] * n[1], m[0] * n[2] + m[2] * n[3], m[1] * n[2] + m[3] * n[3], m[0] * n[4] + m[2] * n[5] + m[4], m[1] * n[4] + m[3] * n[5] + m[5]];
  const OPS = { 'source-over': 0, 'destination-over': 1, multiply: 2, screen: 3, 'destination-out': 4, lighten: 5, 'source-atop': 6, 'destination-in': 7, xor: 8 };
  function parseFont(f) {   // "italic bold 16px Arial" -> px, bold, italic, family
    f = String(f || '10px sans-serif');
    const m = /(\d+(?:\.\d+)?)(px|pt|em|rem)/.exec(f); let px = m ? parseFloat(m[1]) * (m[2] === 'pt' ? 4 / 3 : m[2] === 'em' || m[2] === 'rem' ? 16 : 1) : 10;
    const fam = m ? f.slice(f.indexOf(m[0]) + m[0].length).replace(/^\s*\/\s*\S+/, '').trim() : 'sans-serif';
    return { px, bold: /\bbold\b|\b[6-9]00\b/.test(f), italic: /\bitalic\b|\boblique\b/.test(f), family: fam.toLowerCase() || 'sans-serif' };
  }
  let cvSeq = 1;
  G.__ppCanvasNewId = () => cvSeq++;   // b51: WebGL canvases share the numbering (one picture per canvas)
  class CanvasRenderingContext2D {
    constructor(canvas) {
      this.canvas = canvas; this._id = cvSeq++;
      this._st = { fillStyle: '#000000', strokeStyle: '#000000', lineWidth: 1, lineCap: 'butt', lineJoin: 'miter', miterLimit: 10, globalAlpha: 1, font: '10px sans-serif',
        textAlign: 'start', textBaseline: 'alphabetic', dash: [], dashOffset: 0, m: [1, 0, 0, 1, 0, 0], op: 'source-over', shadowBlur: 0, shadowColor: 'rgba(0,0,0,0)', shadowOffsetX: 0, shadowOffsetY: 0,
        imageSmoothingEnabled: true, filter: 'none', direction: 'inherit', letterSpacing: '0px' };
      this._stack = [];
      this._size();
    }
    _size() { const w = +this.canvas.getAttribute('width') || 300, h = +this.canvas.getAttribute('height') || 150; this._w = w; this._h = h;
      this.canvas.__ppinternal = true; this.canvas.setAttribute('data-ppcanvas', String(this._id)); this.canvas.__ppinternal = false;
      G.__N.cv(this._id, 'size', [w, h], '', ''); this._dirty(); }
    _dirty() { if (G.__ppMarkDirty) G.__ppMarkDirty(); }
    _src(style) { const a = this._st.globalAlpha; if (style instanceof CanvasGradient) return style._spec(a); if (style instanceof CanvasPattern) return 'c 0.5 0.5 0.5 ' + a;
      const c = parseColor(style) || [0, 0, 0, 1]; return 'c ' + c[0] + ' ' + c[1] + ' ' + c[2] + ' ' + c[3] * a; }
    _op(op, nums, s1, s2) { return G.__N.cv(this._id, op, nums || [], s1 || '', s2 || ''); }
    // state
    save() { this._stack.push(JSON.parse(JSON.stringify(Object.assign({}, this._st, { fillStyle: typeof this._st.fillStyle === 'string' ? this._st.fillStyle : null, strokeStyle: typeof this._st.strokeStyle === 'string' ? this._st.strokeStyle : null }))));
      this._stack[this._stack.length - 1]._fo = this._st.fillStyle; this._stack[this._stack.length - 1]._so = this._st.strokeStyle; this._op('save'); }
    restore() { const s = this._stack.pop(); if (!s) return; s.fillStyle = s._fo; s.strokeStyle = s._so; delete s._fo; delete s._so; this._st = s; this._op('restore'); this._op('matrix', this._st.m); this._op('alpha_op', [OPS[this._st.op] || 0]); }
    reset() { this._stack = []; this._st.m = [1, 0, 0, 1, 0, 0]; this._size(); }
    get fillStyle() { return this._st.fillStyle; } set fillStyle(v) { this._st.fillStyle = v; }
    get strokeStyle() { return this._st.strokeStyle; } set strokeStyle(v) { this._st.strokeStyle = v; }
    get lineWidth() { return this._st.lineWidth; } set lineWidth(v) { if (v > 0) this._st.lineWidth = +v; }
    get lineCap() { return this._st.lineCap; } set lineCap(v) { this._st.lineCap = v; }
    get lineJoin() { return this._st.lineJoin; } set lineJoin(v) { this._st.lineJoin = v; }
    get miterLimit() { return this._st.miterLimit; } set miterLimit(v) { this._st.miterLimit = +v; }
    get globalAlpha() { return this._st.globalAlpha; } set globalAlpha(v) { if (v >= 0 && v <= 1) this._st.globalAlpha = +v; }
    get globalCompositeOperation() { return this._st.op; } set globalCompositeOperation(v) { this._st.op = v; this._op('alpha_op', [OPS[v] || 0]); }
    get font() { return this._st.font; } set font(v) { this._st.font = v; }
    get textAlign() { return this._st.textAlign; } set textAlign(v) { this._st.textAlign = v; }
    get textBaseline() { return this._st.textBaseline; } set textBaseline(v) { this._st.textBaseline = v; }
    get lineDashOffset() { return this._st.dashOffset; } set lineDashOffset(v) { this._st.dashOffset = +v; }
    setLineDash(a) { this._st.dash = (a || []).map(Number); } getLineDash() { return this._st.dash.slice(); }
    get imageSmoothingEnabled() { return this._st.imageSmoothingEnabled; } set imageSmoothingEnabled(v) { this._st.imageSmoothingEnabled = !!v; }
    // the canvas's shadow / filter / direction exist (pages set them); not drawn
    // transform
    _setM(m) { this._st.m = m; this._op('matrix', m); }
    translate(x, y) { this._setM(mul(this._st.m, [1, 0, 0, 1, x, y])); }
    scale(x, y) { this._setM(mul(this._st.m, [x, 0, 0, y, 0, 0])); }
    rotate(r) { const c = Math.cos(r), s = Math.sin(r); this._setM(mul(this._st.m, [c, s, -s, c, 0, 0])); }
    transform(a, b, c, d, e, f) { this._setM(mul(this._st.m, [a, b, c, d, e, f])); }
    setTransform(a, b, c, d, e, f) { if (a && typeof a === 'object') { const m = a; this._setM([m.a, m.b, m.c, m.d, m.e, m.f]); } else this._setM(a === undefined ? [1, 0, 0, 1, 0, 0] : [a, b, c, d, e, f]); }
    resetTransform() { this._setM([1, 0, 0, 1, 0, 0]); }
    getTransform() { const m = this._st.m; return { a: m[0], b: m[1], c: m[2], d: m[3], e: m[4], f: m[5], is2D: true, isIdentity: m.join() === '1,0,0,1,0,0' }; }
    // paths
    beginPath() { this._op('begin'); }
    moveTo(x, y) { this._op('move', [x, y]); }
    lineTo(x, y) { this._op('line', [x, y]); }
    bezierCurveTo(a, b, c, d, e, f) { this._op('bezier', [a, b, c, d, e, f]); }
    quadraticCurveTo(a, b, c, d) { this._op('quad', [a, b, c, d]); }
    arc(x, y, r, a0, a1, ccw) { this._op('arc', [x, y, Math.max(0, r), a0, a1, ccw ? 1 : 0]); }
    arcTo(x1, y1, x2, y2, r) { this.lineTo(x1, y1); this.lineTo(x2, y2); }   // approximated by its corner
    ellipse(x, y, rx, ry, rot, a0, a1, ccw) { this._op('ellipse', [x, y, rx, ry, rot, a0, a1, ccw ? 1 : 0]); }
    rect(x, y, w, h) { this._op('rect', [x, y, w, h]); }
    roundRect(x, y, w, h, r) { r = Array.isArray(r) ? r[0] || 0 : +r || 0; r = Math.min(r, Math.abs(w) / 2, Math.abs(h) / 2);
      this.moveTo(x + r, y); this.lineTo(x + w - r, y); this.arc(x + w - r, y + r, r, -Math.PI / 2, 0); this.lineTo(x + w, y + h - r); this.arc(x + w - r, y + h - r, r, 0, Math.PI / 2);
      this.lineTo(x + r, y + h); this.arc(x + r, y + h - r, r, Math.PI / 2, Math.PI); this.lineTo(x, y + r); this.arc(x + r, y + r, r, Math.PI, Math.PI * 1.5); this.closePath(); }
    closePath() { this._op('close'); }
    fill(a, b) { const rule = (typeof a === 'string' ? a : b) === 'evenodd' ? 1 : 0; if (a && typeof a === 'object' && a._replay) { this.beginPath(); a._replay(this); } this._op('fill', [rule], this._src(this._st.fillStyle)); this._dirty(); }
    _strokeNums() { const s = this._st; return [s.lineWidth, s.lineCap === 'round' ? 1 : s.lineCap === 'square' ? 2 : 0, s.lineJoin === 'round' ? 1 : s.lineJoin === 'bevel' ? 2 : 0, s.miterLimit, s.dashOffset].concat(s.dash); }
    stroke(p) { if (p && p._replay) { this.beginPath(); p._replay(this); } this._op('stroke', this._strokeNums(), this._src(this._st.strokeStyle)); this._dirty(); }
    clip(a, b) { const rule = (typeof a === 'string' ? a : b) === 'evenodd' ? 1 : 0; this._op('clip', [rule]); }
    isPointInPath(x, y) { return this._op('inpath', [x, y]) === 1; }
    isPointInStroke() { return false; }
    fillRect(x, y, w, h) { this._op('fillRect', [x, y, w, h], this._src(this._st.fillStyle)); this._dirty(); }
    strokeRect(x, y, w, h) { this._op('strokeRect', [x, y, w, h, this._st.lineWidth], this._src(this._st.strokeStyle)); this._dirty(); }
    clearRect(x, y, w, h) { this._op('clearRect', [x, y, w, h]); this._dirty(); }
    // text
    _text(t, x, y, stroke, maxw) { const f = parseFont(this._st.font); const al = this._st.textAlign; const bl = this._st.textBaseline;
      const a = al === 'center' ? 1 : al === 'right' || al === 'end' ? 2 : 0; const b = bl === 'top' || bl === 'hanging' ? 1 : bl === 'middle' ? 2 : bl === 'bottom' || bl === 'ideographic' ? 3 : 0;
      this._op('text', [x, y, f.px, f.bold ? 1 : 0, f.italic ? 1 : 0, a, b, stroke ? 1 : 0, this._st.lineWidth], this._src(stroke ? this._st.strokeStyle : this._st.fillStyle), f.family + '\t' + String(t)); this._dirty(); }
    fillText(t, x, y, m) { this._text(t, x, y, false, m); }
    strokeText(t, x, y, m) { this._text(t, x, y, true, m); }
    measureText(t) { const f = parseFont(this._st.font); const w = this._op('measure', [0, 0, f.px, f.bold ? 1 : 0, f.italic ? 1 : 0], '', f.family + '\t' + String(t));
      return { width: w, actualBoundingBoxLeft: 0, actualBoundingBoxRight: w, actualBoundingBoxAscent: f.px * 0.8, actualBoundingBoxDescent: f.px * 0.2, fontBoundingBoxAscent: f.px * 0.8, fontBoundingBoxDescent: f.px * 0.2 }; }
    // pictures
    drawImage(img, a, b, c, d, e, f, g, h) {
      if (!img) return;
      let src = '';
      if (img._ctx) src = 'ppweb-canvas:' + img._ctx._id;
      else if (img.getContext && img.__pp2d) src = 'ppweb-canvas:' + img.__pp2d._id;
      else src = img.currentSrc || (img.getAttribute && img.getAttribute('src')) || img.src || '';
      if (!src) return;
      if (!/^(data:|ppweb-canvas:|https?:)/.test(src)) try { src = new URL(src, G.location.href).href; } catch (x) {}
      const iw = +(img.naturalWidth || img.width || (img.getAttribute && img.getAttribute('width')) || 0) || 0, ih = +(img.naturalHeight || img.height || (img.getAttribute && img.getAttribute('height')) || 0) || 0;
      let sx = 0, sy = 0, sw = iw, sh = ih, dx, dy, dw, dh;
      if (c === undefined) { dx = a; dy = b; dw = iw; dh = ih; } else if (e === undefined) { dx = a; dy = b; dw = c; dh = d; } else { sx = a; sy = b; sw = c; sh = d; dx = e; dy = f; dw = g; dh = h; }
      this._op('image', [sx, sy, sw || 0, sh || 0, dx, dy, dw || sw || 0, dh || sh || 0, this._st.globalAlpha], src);
      this._dirty();
    }
    createLinearGradient(x0, y0, x1, y1) { return new CanvasGradient('l', [x0, y0, x1, y1]); }
    createRadialGradient(x0, y0, r0, x1, y1, r1) { return new CanvasGradient('r', [x0, y0, r0, x1, y1, r1]); }
    createConicGradient(a, x, y) { return new CanvasGradient('r', [x, y, 0, x, y, 100]); }
    createPattern(img) { return new CanvasPattern(img); }
    getImageData(x, y, w, h) { const buf = G.__N.cvGet(this._id, x, y, w, h); const data = new Uint8ClampedArray(buf || new ArrayBuffer(w * h * 4)); return { width: w, height: h, data, colorSpace: 'srgb' }; }
    putImageData(im, x, y) { G.__N.cvPut(this._id, x, y, im.width, im.height, im.data.buffer || im.data); this._dirty(); }
    createImageData(w, h) { if (w && w.width) { h = w.height; w = w.width; } return { width: w, height: h, data: new Uint8ClampedArray(w * h * 4), colorSpace: 'srgb' }; }
    getContextAttributes() { return { alpha: true, desynchronized: false, colorSpace: 'srgb', willReadFrequently: false }; }
    isContextLost() { return false; }
  }
  // Path2D: recorded, replayed into a context's path
  class Path2D {
    constructor(p) { this._c = []; if (p && p._c) this._c = p._c.slice(); }
    _rec(n, a) { this._c.push([n, a]); }
    _replay(ctx) { for (const [n, a] of this._c) ctx[n](...a); }
    addPath(p) { if (p && p._c) this._c.push(...p._c); }
  }
  for (const n of ['moveTo', 'lineTo', 'bezierCurveTo', 'quadraticCurveTo', 'arc', 'arcTo', 'ellipse', 'rect', 'roundRect', 'closePath']) Path2D.prototype[n] = function (...a) { this._rec(n, a); };
  G.CanvasRenderingContext2D = CanvasRenderingContext2D; G.CanvasGradient = CanvasGradient; G.CanvasPattern = CanvasPattern; G.Path2D = Path2D;
  G.__ppCanvasInstall = (proto) => {
    proto.getContext = function (kind, attrs) {
      if (kind === 'webgl2') {   // b52: WebGL 2 (the same native context: OpenGL ES 3 / desktop 3.3 core)
        if (this.__ppgl2 === undefined && G.__ppMakeWebGL2) this.__ppgl2 = G.__ppMakeWebGL2(this, attrs) || null;
        return this.__ppgl2 || null;
      }
      if (kind === 'webgl' || kind === 'experimental-webgl') {   // b51: WebGL 1 (webgl.js + ppweb_webgl.cpp)
        if (this.__pp2d) return null;
        if (!this.__ppgl && G.__ppMakeWebGL) this.__ppgl = G.__ppMakeWebGL(this, attrs);
        return this.__ppgl || null;
      }
      if (kind !== '2d' || this.__ppgl) return null;   // webgl2: none
      if (!this.__pp2d) { this.__pp2d = new CanvasRenderingContext2D(this); this._ctx = this.__pp2d; }
      return this.__pp2d;
    };
    proto.toDataURL = function () { return 'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg=='; };
    proto.toBlob = function (cb) { if (cb) G.setTimeout(() => cb(new G.Blob([''], { type: 'image/png' })), 0); };
    proto.captureStream = function () { return null; };
    for (const k of ['width', 'height']) Object.defineProperty(proto, k, { get() { return +(this.getAttribute(k) || (k === 'width' ? 300 : 150)); },
      set(v) { this.setAttribute(k, String(Math.max(0, Math.floor(+v || 0)))); if (this.__pp2d) this.__pp2d._size(); if (this.__ppgl) this.__ppgl._resize(); }, configurable: true });
  };
})();
