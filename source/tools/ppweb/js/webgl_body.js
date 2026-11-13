  const G = globalThis;
  class WebGLObject { constructor(id, kind) { this._id = id; this._k = kind; } }
  class WebGLBuffer extends WebGLObject {} class WebGLTexture extends WebGLObject {} class WebGLProgram extends WebGLObject {}
  class WebGLShader extends WebGLObject {} class WebGLFramebuffer extends WebGLObject {} class WebGLRenderbuffer extends WebGLObject {}
  class WebGLVertexArrayObject extends WebGLObject {}
  class WebGLUniformLocation { constructor(loc, prog) { this._loc = loc; this._p = prog; } }
  class WebGLActiveInfo { constructor(o) { this.name = o.name; this.size = o.size; this.type = o.type; } }
  class WebGLShaderPrecisionFormat { constructor(o) { this.rangeMin = o.rangeMin; this.rangeMax = o.rangeMax; this.precision = o.precision; } }
  const id = (o) => (o && o._id !== undefined ? o._id : 0);
  const val = (a) => (a && a._id !== undefined ? a._id : a && a._loc !== undefined ? a._loc : a === true ? 1 : a === false ? 0 : a == null ? 0 : a);
  // getParameter: which kind of value an enum gives (the rest are integers; the bindings are kept here)
  const P_STR = [0x1F00, 0x1F01, 0x1F02, 0x8B8C];
  const P_I4 = [0x0BA2, 0x0C10], P_I2 = [0x0D3A], P_F2 = [0x846E, 0x846D, 0x0B70], P_F4 = [0x0C22, 0x8005], P_B4 = [0x0C23];
  const P_B = [0x0B72, 0x0BE2, 0x0B44, 0x0B71, 0x0BD0, 0x8037, 0x80AB, 0x0C11, 0x0B90, 0x80A0, 0x809E];
  const P_F = [0x0B73, 0x0B21, 0x8038, 0x2A00, 0x80AA];
  // the shared implementation: WebGLRenderingContext and WebGL2RenderingContext are siblings (as in browsers, where
  // neither is an instance of the other - three.js tells WebGL 1 from 2 that way)
  class WebGLContextBase {
    constructor(canvas, attrs) {
      this.canvas = canvas; this._attrs = Object.assign({ alpha: true, depth: true, stencil: false, antialias: false, premultipliedAlpha: true, preserveDrawingBuffer: false, powerPreference: 'default', failIfMajorPerformanceCaveat: false }, attrs || {});
      this._cid = G.__ppCanvasNewId();
      this._w = +canvas.getAttribute('width') || 300; this._h = +canvas.getAttribute('height') || 150;
      this._c = G.__N.gl(0, OPN.create, this._w, this._h, this._cid);
      this._bind = {}; this._flip = false; this._premul = false; this._lost = false;
      if (this._c) { canvas.__ppinternal = true; canvas.setAttribute('data-ppcanvas', String(this._cid)); canvas.__ppinternal = false; }
    }
    get drawingBufferWidth() { return this._w; } get drawingBufferHeight() { return this._h; }
    _gl(op, ...a) { return G.__N.gl(this._c, op, ...a); }
    _dirty() { if (G.__ppMarkDirty) G.__ppMarkDirty(); }
    _resize() { const w = +this.canvas.getAttribute('width') || 300, h = +this.canvas.getAttribute('height') || 150; if (w !== this._w || h !== this._h) { this._w = w; this._h = h; this._gl(OPN.resize, w, h); this._dirty(); } }
    getContextAttributes() { return Object.assign({}, this._attrs); }
    isContextLost() { return false; }
    getSupportedExtensions() { return ['OES_vertex_array_object', 'ANGLE_instanced_arrays', 'OES_element_index_uint', 'OES_standard_derivatives', 'OES_texture_float', 'EXT_blend_minmax', 'WEBGL_lose_context']; }
    getExtension(n) {
      const s = this;
      switch (n) {
        case 'OES_vertex_array_object': return { VERTEX_ARRAY_BINDING_OES: 0x85B5, createVertexArrayOES: () => new WebGLVertexArrayObject(s._gl(OPN.createVertexArray), 'vao'),
          deleteVertexArrayOES: (v) => s._gl(OPN.deleteVertexArray, id(v)), isVertexArrayOES: (v) => !!v, bindVertexArrayOES: (v) => s._gl(OPN.bindVertexArray, id(v)) };
        case 'ANGLE_instanced_arrays': return { VERTEX_ATTRIB_ARRAY_DIVISOR_ANGLE: 0x88FE, drawArraysInstancedANGLE: (m, f, c, n) => { s._gl(OPN.drawArraysInstanced, m, f, c, n); s._dirty(); },
          drawElementsInstancedANGLE: (m, c, t, o, n) => { s._gl(OPN.drawElementsInstanced, m, c, t, o, n); s._dirty(); }, vertexAttribDivisorANGLE: (i, d) => s._gl(OPN.vertexAttribDivisor, i, d) };
        case 'OES_element_index_uint': case 'OES_texture_float': case 'EXT_blend_minmax': return n === 'EXT_blend_minmax' ? { MIN_EXT: 0x8007, MAX_EXT: 0x8008 } : {};
        case 'OES_standard_derivatives': return { FRAGMENT_SHADER_DERIVATIVE_HINT_OES: 0x8B8B };
        case 'WEBGL_lose_context': return { loseContext() {}, restoreContext() {} };
        default: return null;
      }
    }
    // objects
    createBuffer() { return new WebGLBuffer(this._gl(OPN.createBuffer), 'buffer'); }
    createTexture() { return new WebGLTexture(this._gl(OPN.createTexture), 'texture'); }
    createProgram() { return new WebGLProgram(this._gl(OPN.createProgram), 'program'); }
    createShader(t) { return new WebGLShader(this._gl(OPN.createShader, t), 'shader'); }
    createFramebuffer() { return new WebGLFramebuffer(this._gl(OPN.createFramebuffer), 'fb'); }
    createRenderbuffer() { return new WebGLRenderbuffer(this._gl(OPN.createRenderbuffer), 'rb'); }
    deleteBuffer(o) { if (o) this._gl(OPN.deleteBuffer, id(o)); } deleteTexture(o) { if (o) this._gl(OPN.deleteTexture, id(o)); }
    deleteProgram(o) { if (o) this._gl(OPN.deleteProgram, id(o)); } deleteShader(o) { if (o) this._gl(OPN.deleteShader, id(o)); }
    deleteFramebuffer(o) { if (o) this._gl(OPN.deleteFramebuffer, id(o)); } deleteRenderbuffer(o) { if (o) this._gl(OPN.deleteRenderbuffer, id(o)); }
    isBuffer(o) { return !!o && this._gl(OPN.isObject, 0, id(o)); } isTexture(o) { return !!o && this._gl(OPN.isObject, 1, id(o)); } isProgram(o) { return !!o && this._gl(OPN.isObject, 2, id(o)); }
    isShader(o) { return !!o && this._gl(OPN.isObject, 3, id(o)); } isFramebuffer(o) { return !!o && this._gl(OPN.isObject, 4, id(o)); } isRenderbuffer(o) { return !!o && this._gl(OPN.isObject, 5, id(o)); }
    // bindings (kept for getParameter)
    bindBuffer(t, b) { this._bind[t] = b || null; this._gl(OPN.bindBuffer, t, id(b)); }
    bindTexture(t, x) { this._bind[t === 0x0DE1 ? 0x8069 : 0x8514] = x || null; this._gl(OPN.bindTexture, t, id(x)); }
    bindFramebuffer(t, f) { this._bind[0x8CA6] = f || null; this._gl(OPN.bindFramebuffer, t, id(f)); }
    bindRenderbuffer(t, r) { this._bind[0x8CA7] = r || null; this._gl(OPN.bindRenderbuffer, t, id(r)); }
    useProgram(p) { this._bind[0x8B8D] = p || null; this._gl(OPN.useProgram, id(p)); }
    // data
    bufferData(t, d, u) { if (typeof d === 'number') this._gl(OPN.bufferData, t, null, d, u); else this._gl(OPN.bufferData, t, d, 0, u); }
    bufferSubData(t, off, d) { this._gl(OPN.bufferSubData, t, off, d); }
    shaderSource(s, src) { this._gl(OPN.shaderSource, id(s), String(src)); s._src = String(src); }
    getShaderSource(s) { return s && s._src !== undefined ? s._src : null; }
    getShaderParameter(s, p) { return this._gl(OPN.getShaderParameter, id(s), p); }
    getProgramParameter(p, n) { return this._gl(OPN.getProgramParameter, id(p), n); }
    getShaderInfoLog(s) { return this._gl(OPN.getShaderInfoLog, id(s)); }
    getProgramInfoLog(p) { return this._gl(OPN.getProgramInfoLog, id(p)); }
    getAttachedShaders() { return []; }
    getUniformLocation(p, n) { const l = this._gl(OPN.getUniformLocation, id(p), String(n)); return l === null || l === undefined ? null : new WebGLUniformLocation(l, p); }
    getAttribLocation(p, n) { return this._gl(OPN.getAttribLocation, id(p), String(n)); }
    bindAttribLocation(p, i, n) { this._gl(OPN.bindAttribLocation, id(p), i, String(n)); }
    getActiveAttrib(p, i) { const o = this._gl(OPN.getActiveAttrib, id(p), i); return o ? new WebGLActiveInfo(o) : null; }
    getActiveUniform(p, i) { const o = this._gl(OPN.getActiveUniform, id(p), i); return o ? new WebGLActiveInfo(o) : null; }
    getUniform() { return null; }
    getShaderPrecisionFormat() { return new WebGLShaderPrecisionFormat(this._gl(OPN.getShaderPrecisionFormat)); }
    vertexAttribPointer(i, s, t, n, st, off) { this._gl(OPN.vertexAttribPointer, i, s, t, n ? 1 : 0, st, off); }
    drawArrays(m, f, c) { this._gl(OPN.drawArrays, m, f, c); this._dirty(); }
    drawElements(m, c, t, o) { this._gl(OPN.drawElements, m, c, t, o); this._dirty(); }
    clear(b) { this._gl(OPN.clear, b); this._dirty(); }
    pixelStorei(p, v) { if (p === 0x9240) this._flip = !!v; if (p === 0x9241) this._premul = !!v; this._gl(OPN.pixelStorei_gl, p, v === true ? 1 : v === false ? 0 : v); }
    // pictures: (t, l, ifmt, w, h, border, fmt, type, pixels) or (t, l, ifmt, fmt, type, source)
    texImage2D(t, l, ifmt, a, b, c, d, e, f) {
      if (arguments.length >= 9 || (arguments.length >= 8 && typeof a === 'number' && typeof b === 'number' && typeof d === 'number')) { this._gl(OPN.texImage2D, t, l, ifmt, a, b, c, d, e, f == null ? null : f); return; }
      this._texSource(t, l, c, false, 0, 0);
    }
    texSubImage2D(t, l, x, y, a, b, c, d, e) {
      if (arguments.length >= 9) { this._gl(OPN.texSubImage2D, t, l, x, y, a, b, c, d, e); return; }
      this._texSource(t, l, c, true, x, y);
    }
    _texSource(t, l, src, sub, x, y, ifmt) {
      if (!src) return;
      let rgba = null, w = 0, h = 0;
      if (src.__ppimg) { rgba = src.__ppimg.data; w = src.__ppimg.w; h = src.__ppimg.h; }   // an <img> a script loaded
      else if (src.data && src.width && src.height && !src.getContext) { rgba = src.data.buffer || src.data; w = src.width; h = src.height; }   // ImageData
      else if (src.getContext && src.__pp2d) { const im = src.__pp2d.getImageData(0, 0, src.width, src.height); rgba = im.data.buffer; w = im.width; h = im.height; }   // a 2D canvas
      else if (src.tagName === 'IMG') { this._gl(OPN.texImageSource, t, l, src.src || '', sub ? 1 : 0, x, y, null, 0, 0, ifmt || 0); return; }   // a page picture the layout loaded
      if (rgba) this._gl(OPN.texImageSource, t, l, '', sub ? 1 : 0, x, y, rgba, w, h, ifmt || 0);
    }
    compressedTexImage2D() {} compressedTexSubImage2D() {}
    readPixels(x, y, w, h, f, t, d) { this._gl(OPN.readPixels, x, y, w, h, f, t, d); }
    // uniforms with arrays
    uniform1fv(l, v) { if (l) this._gl(OPN.uniformv, 0, 1, l._loc, new Float32Array(v)); } uniform2fv(l, v) { if (l) this._gl(OPN.uniformv, 0, 2, l._loc, new Float32Array(v)); }
    uniform3fv(l, v) { if (l) this._gl(OPN.uniformv, 0, 3, l._loc, new Float32Array(v)); } uniform4fv(l, v) { if (l) this._gl(OPN.uniformv, 0, 4, l._loc, new Float32Array(v)); }
    uniform1iv(l, v) { if (l) this._gl(OPN.uniformv, 1, 1, l._loc, new Int32Array(v)); } uniform2iv(l, v) { if (l) this._gl(OPN.uniformv, 1, 2, l._loc, new Int32Array(v)); }
    uniform3iv(l, v) { if (l) this._gl(OPN.uniformv, 1, 3, l._loc, new Int32Array(v)); } uniform4iv(l, v) { if (l) this._gl(OPN.uniformv, 1, 4, l._loc, new Int32Array(v)); }
    uniformMatrix2fv(l, t, v) { if (l) this._gl(OPN.uniformMatrixv, 2, l._loc, t ? 1 : 0, new Float32Array(v)); }
    uniformMatrix3fv(l, t, v) { if (l) this._gl(OPN.uniformMatrixv, 3, l._loc, t ? 1 : 0, new Float32Array(v)); }
    uniformMatrix4fv(l, t, v) { if (l) this._gl(OPN.uniformMatrixv, 4, l._loc, t ? 1 : 0, new Float32Array(v)); }
    vertexAttrib1fv(i, v) { this._gl(OPN.vertexAttribv, i, 1, new Float32Array(v)); } vertexAttrib2fv(i, v) { this._gl(OPN.vertexAttribv, i, 2, new Float32Array(v)); }
    vertexAttrib3fv(i, v) { this._gl(OPN.vertexAttribv, i, 3, new Float32Array(v)); } vertexAttrib4fv(i, v) { this._gl(OPN.vertexAttribv, i, 4, new Float32Array(v)); }
    // queries
    getError() { return this._gl(OPN.getError) || 0; }
    isEnabled(c) { return !!this._gl(OPN.isEnabled, c); }
    checkFramebufferStatus(t) { return this._gl(OPN.checkFramebufferStatus, t); }
    getBufferParameter(t, p) { return this._gl(OPN.getBufferParameter, t, p); }
    getTexParameter(t, p) { return this._gl(OPN.getTexParameter, t, p); }
    getRenderbufferParameter(t, p) { return this._gl(OPN.getRenderbufferParameter, t, p); }
    getFramebufferAttachmentParameter(t, a, p) { return this._gl(OPN.getFramebufferAttachmentParameter, t, a, p); }
    getVertexAttrib(i, p) { return this._gl(OPN.getVertexAttrib, i, p); }
    getVertexAttribOffset() { return 0; }
    getParameter(p) {
      if (p === 0x1F02) return 'WebGL 1.0 (PS Play ppweb)'; if (p === 0x8B8C) return 'WebGL GLSL ES 1.0 (PS Play ppweb)';
      if (p === 0x1F00) return 'PS Play'; if (p === 0x1F01) return 'ppweb WebGL (Mesa)';
      if (p === 0x9240) return this._flip; if (p === 0x9241) return this._premul; if (p === 0x9243) return 0x9244;
      if (p === 0x8894 || p === 0x8895 || p === 0x8B8D || p === 0x8CA6 || p === 0x8CA7 || p === 0x8069 || p === 0x8514) return this._bind[p] || null;
      if (P_STR.indexOf(p) >= 0) return this._gl(OPN.getParameter, p, 6, 0);
      if (P_I4.indexOf(p) >= 0) return new Int32Array(this._gl(OPN.getParameter, p, 1, 4)); if (P_I2.indexOf(p) >= 0) return new Int32Array(this._gl(OPN.getParameter, p, 1, 2));
      if (P_F2.indexOf(p) >= 0) return new Float32Array(this._gl(OPN.getParameter, p, 3, 2)); if (P_F4.indexOf(p) >= 0) return new Float32Array(this._gl(OPN.getParameter, p, 3, 4));
      if (P_B4.indexOf(p) >= 0) return this._gl(OPN.getParameter, p, 5, 4); if (P_B.indexOf(p) >= 0) return this._gl(OPN.getParameter, p, 4, 0);
      if (P_F.indexOf(p) >= 0) return this._gl(OPN.getParameter, p, 2, 0);
      return this._gl(OPN.getParameter, p, 0, 0);
    }
  }
  // the simple ones: the arguments as numbers (objects -> their ids, booleans -> 0 / 1)
  for (const n of SIMPLE) {
    if (WebGLContextBase.prototype[n]) continue;
    const op = OPN[n];
    WebGLContextBase.prototype[n] = function (...a) { return G.__N.gl(this._c, op, ...a.map(val)); };
  }
  class WebGLRenderingContext extends WebGLContextBase {}
  for (const k of Object.keys(GLC)) { WebGLContextBase.prototype[k] = GLC[k]; WebGLRenderingContext[k] = GLC[k]; }
  for (const k of Object.keys(GLC2)) if (WebGLContextBase.prototype[k] === undefined && GLC[k] === undefined && /^(RGBA8)$/.test(k)) { WebGLContextBase.prototype[k] = GLC2[k]; WebGLRenderingContext[k] = GLC2[k]; }
  G.WebGLRenderingContext = WebGLRenderingContext; G.WebGLBuffer = WebGLBuffer; G.WebGLTexture = WebGLTexture; G.WebGLProgram = WebGLProgram;
  G.WebGLShader = WebGLShader; G.WebGLFramebuffer = WebGLFramebuffer; G.WebGLRenderbuffer = WebGLRenderbuffer; G.WebGLUniformLocation = WebGLUniformLocation;
  G.WebGLActiveInfo = WebGLActiveInfo; G.WebGLShaderPrecisionFormat = WebGLShaderPrecisionFormat;
  G.__ppMakeWebGL = (canvas, attrs) => { const g = new WebGLRenderingContext(canvas, attrs); return g._c ? g : null; };
  // ---------------------------------------------------------------- WebGL 2 (b52)
  class WebGLSampler extends WebGLObject {} class WebGLQuery extends WebGLObject {} class WebGLTransformFeedback extends WebGLObject {}
  class WebGLSync { constructor(id) { this._sid = id; } }
  const isView = (d) => ArrayBuffer.isView(d) || d instanceof ArrayBuffer;
  const isSource = (d) => d && typeof d === 'object' && !isView(d);
  // a view of (data, srcOffset in elements, length in elements)
  const sub = (d, off, len) => {
    if (off === undefined && len === undefined) return d;
    off = off || 0;
    if (d instanceof ArrayBuffer) d = new Uint8Array(d);
    if (d instanceof DataView) d = new Uint8Array(d.buffer, d.byteOffset, d.byteLength);
    return len ? d.subarray(off, off + len) : d.subarray(off);
  };
  class WebGL2RenderingContext extends WebGLContextBase {
    getSupportedExtensions() { return ['EXT_color_buffer_float', 'EXT_color_buffer_half_float', 'EXT_float_blend', 'OES_texture_float_linear', 'EXT_texture_filter_anisotropic', 'WEBGL_lose_context']; }
    getExtension(n) {
      switch (n) {
        case 'EXT_color_buffer_float': case 'EXT_color_buffer_half_float': case 'EXT_float_blend': case 'OES_texture_float_linear': return {};
        case 'EXT_texture_filter_anisotropic': return { TEXTURE_MAX_ANISOTROPY_EXT: 0x84FE, MAX_TEXTURE_MAX_ANISOTROPY_EXT: 0x84FF };
        case 'WEBGL_lose_context': return { loseContext() {}, restoreContext() {} };
        default: return null;
      }
    }
    getParameter(p) {
      if (p === 0x1F02) return 'WebGL 2.0 (PS Play ppweb)'; if (p === 0x8B8C) return 'WebGL GLSL ES 3.00 (PS Play ppweb)';
      if (p === 0x85B5 || p === 0x8A28 || p === 0x8CAA || p === 0x8C1D || p === 0x806A || p === 0x8919 || p === 0x8F36 || p === 0x8F37 || p === 0x8E25 || p === 0x88ED || p === 0x88EF) return this._bind[p] || null;
      if (p === 0x84FF) return this._gl(OPN.getParameter, p, 2, 0);
      return super.getParameter(p);
    }
    // objects
    createVertexArray() { return new WebGLVertexArrayObject(this._gl(OPN.createVertexArray), 'vao'); }
    deleteVertexArray(o) { if (o) this._gl(OPN.deleteVertexArray, id(o)); }
    isVertexArray(o) { return !!o && o instanceof WebGLVertexArrayObject; }
    bindVertexArray(o) { this._bind[0x85B5] = o || null; this._gl(OPN.bindVertexArray, id(o)); }
    createSampler() { return new WebGLSampler(this._gl(OPN.createSampler), 'sampler'); } deleteSampler(o) { if (o) this._gl(OPN.deleteSampler, id(o)); }
    isSampler(o) { return !!o && o instanceof WebGLSampler; }
    bindSampler(u, s2) { this._gl(OPN.bindSampler, u, id(s2)); }
    createQuery() { return new WebGLQuery(this._gl(OPN.createQuery), 'query'); } deleteQuery(o) { if (o) this._gl(OPN.deleteQuery, id(o)); }
    isQuery(o) { return !!o && o instanceof WebGLQuery; } getQuery() { return null; }
    getQueryParameter(q, p) { return this._gl(OPN.getQueryParameter, id(q), p); }
    createTransformFeedback() { return new WebGLTransformFeedback(this._gl(OPN.createTransformFeedback), 'tf'); }
    deleteTransformFeedback(o) { if (o) this._gl(OPN.deleteTransformFeedback, id(o)); } isTransformFeedback(o) { return !!o && o instanceof WebGLTransformFeedback; }
    fenceSync() { return new WebGLSync(this._gl(OPN.fenceSync)); }
    clientWaitSync(sy, flags) { return this._gl(OPN.clientWaitSync, sy ? sy._sid : 0, flags || 0); }
    waitSync() {} deleteSync(sy) { if (sy) this._gl(OPN.deleteSync, sy._sid); } isSync(sy) { return sy instanceof WebGLSync; }
    getSyncParameter(sy, p) { return this._gl(OPN.getSyncParameter, sy ? sy._sid : 0, p); }
    // bindings kept for getParameter
    bindFramebuffer(t, f) { if (t === 0x8CA8) this._bind[0x8CAA] = f || null; else { this._bind[0x8CA6] = f || null; if (t === 0x8D40) this._bind[0x8CAA] = f || null; } this._gl(OPN.bindFramebuffer, t, id(f)); }
    bindBuffer(t, b) { super.bindBuffer(t, b); if (t === 0x8A11) this._bind[0x8A28] = b || null; if (t === 0x88EB) this._bind[0x88ED] = b || null; if (t === 0x88EC) this._bind[0x88EF] = b || null; }
    bindTexture(t, x) { if (t === 0x8C1A) this._bind[0x8C1D] = x || null; else if (t === 0x806F) this._bind[0x806A] = x || null; this._gl(OPN.bindTexture, t, id(x)); if (t === 0x0DE1 || t === 0x8513) super.bindTexture(t, x); }
    // buffers with offsets
    bufferData(t, d, u, off, len) { if (typeof d === 'number' || d == null) return super.bufferData(t, d, u); super.bufferData(t, sub(d, off, len), u); }
    bufferSubData(t, dst, d, off, len) { super.bufferSubData(t, dst, sub(d, off, len)); }
    getBufferSubData(t, srcOff, dst, dstOff, len) { this._gl(OPN.getBufferSubData, t, srcOff, sub(dst, dstOff, len)); }
    // pictures: WebGL 2 forms (with width / height and a source or pixels) and the WebGL 1 ones
    texImage2D(t, l, ifmt, a, b, c, d, e, f, g) {
      if (arguments.length >= 9) {
        if (isSource(f)) { this._texSource(t, l, f, false, 0, 0, ifmt); return; }
        if (typeof f === 'number') { this._gl(OPN.texImage2D, t, l, ifmt, a, b, c, d, e, null); return; }   // (a PBO offset: storage only)
        this._gl(OPN.texImage2D, t, l, ifmt, a, b, c, d, e, f == null ? null : sub(f, g)); return;
      }
      if (arguments.length === 6 && isSource(c)) { this._texSource(t, l, c, false, 0, 0, ifmt === 0x1908 ? 0 : ifmt); return; }
      super.texImage2D(...arguments);
    }
    texSubImage2D(t, l, x, y, a, b, c, d, e, f) {
      if (arguments.length >= 9) {
        if (isSource(e)) { this._texSource(t, l, e, true, x, y); return; }
        if (typeof e === 'number') return;
        this._gl(OPN.texSubImage2D, t, l, x, y, a, b, c, d, sub(e, f)); return;
      }
      super.texSubImage2D(...arguments);
    }
    texImage3D(t, l, ifmt, w, h, dp, border, fmt, type, src, off) {
      if (isSource(src)) return;   // pictures into array / 3D textures: not yet
      this._gl(OPN.texImage3D, t, l, ifmt, w, h, dp, border, fmt, type, typeof src === 'number' || src == null ? null : sub(src, off));
    }
    texSubImage3D(t, l, x, y, z, w, h, dp, fmt, type, src, off) { if (src && !isSource(src) && typeof src !== 'number') this._gl(OPN.texSubImage3D, t, l, x, y, z, w, h, dp, fmt, type, sub(src, off)); }
    compressedTexImage3D() {} compressedTexSubImage3D() {}
    readPixels(x, y, w, h, f, t, d, off) { if (typeof d === 'number') return; super.readPixels(x, y, w, h, f, t, sub(d, off)); }
    // uniforms: offsets / lengths, unsigned ints, non-square matrices
    uniform1fv(l, v, o, n) { super.uniform1fv(l, sub(v, o, n)); } uniform2fv(l, v, o, n) { super.uniform2fv(l, sub(v, o, n)); }
    uniform3fv(l, v, o, n) { super.uniform3fv(l, sub(v, o, n)); } uniform4fv(l, v, o, n) { super.uniform4fv(l, sub(v, o, n)); }
    uniform1iv(l, v, o, n) { super.uniform1iv(l, sub(v, o, n)); } uniform2iv(l, v, o, n) { super.uniform2iv(l, sub(v, o, n)); }
    uniform3iv(l, v, o, n) { super.uniform3iv(l, sub(v, o, n)); } uniform4iv(l, v, o, n) { super.uniform4iv(l, sub(v, o, n)); }
    uniformMatrix2fv(l, t, v, o, n) { super.uniformMatrix2fv(l, t, sub(v, o, n)); } uniformMatrix3fv(l, t, v, o, n) { super.uniformMatrix3fv(l, t, sub(v, o, n)); }
    uniformMatrix4fv(l, t, v, o, n) { super.uniformMatrix4fv(l, t, sub(v, o, n)); }
    uniform1uiv(l, v, o, n) { if (l) this._gl(OPN.uniformuiv, 1, l._loc, new Uint32Array(sub(v, o, n))); } uniform2uiv(l, v, o, n) { if (l) this._gl(OPN.uniformuiv, 2, l._loc, new Uint32Array(sub(v, o, n))); }
    uniform3uiv(l, v, o, n) { if (l) this._gl(OPN.uniformuiv, 3, l._loc, new Uint32Array(sub(v, o, n))); } uniform4uiv(l, v, o, n) { if (l) this._gl(OPN.uniformuiv, 4, l._loc, new Uint32Array(sub(v, o, n))); }
    uniformMatrix2x3fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 2, 3, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix2x4fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 2, 4, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix3x2fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 3, 2, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix3x4fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 3, 4, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix4x2fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 4, 2, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    uniformMatrix4x3fv(l, t, v, o, n) { if (l) this._gl(OPN.uniformMatrixNMv, 4, 3, l._loc, t ? 1 : 0, new Float32Array(sub(v, o, n))); }
    vertexAttribI4iv(i, v) { this._gl(OPN.vertexAttribIv, 0, i, new Int32Array(v)); } vertexAttribI4uiv(i, v) { this._gl(OPN.vertexAttribIv, 1, i, new Uint32Array(v)); }
    vertexAttribIPointer(i, s2, t, st, off) { this._gl(OPN.vertexAttribIPointer, i, s2, t, st, off); }
    // uniform blocks
    getUniformBlockIndex(p, n) { return this._gl(OPN.getUniformBlockIndex, id(p), String(n)); }
    getActiveUniformBlockParameter(p, b, n) { const r = this._gl(OPN.getActiveUniformBlockParameter, id(p), b, n); return Array.isArray(r) ? new Uint32Array(r) : r; }
    getActiveUniformBlockName(p, b) { return this._gl(OPN.getActiveUniformBlockName, id(p), b); }
    getUniformIndices(p, names) { return this._gl(OPN.getUniformIndices, id(p), Array.from(names, String)); }
    getActiveUniforms(p, idx, n) { return this._gl(OPN.getActiveUniforms, id(p), Array.from(idx), n); }
    // drawing
    drawBuffers(b) { this._gl(OPN.drawBuffers, Array.from(b)); }
    readBuffer(s2) { this._gl(OPN.readBuffer, s2); }
    drawRangeElements(m, s2, e, c, t, o) { this._gl(OPN.drawRangeElements, m, s2, e, c, t, o); this._dirty(); }
    drawArraysInstanced(m, f, c, n) { this._gl(OPN.drawArraysInstanced, m, f, c, n); this._dirty(); }
    drawElementsInstanced(m, c, t, o, n) { this._gl(OPN.drawElementsInstanced, m, c, t, o, n); this._dirty(); }
    clearBufferfv(b, d, v, o) { this._gl(OPN.clearBufferv, 0, b, d, new Float32Array(sub(v, o))); this._dirty(); }
    clearBufferiv(b, d, v, o) { this._gl(OPN.clearBufferv, 1, b, d, new Int32Array(sub(v, o))); this._dirty(); }
    clearBufferuiv(b, d, v, o) { this._gl(OPN.clearBufferv, 2, b, d, new Uint32Array(sub(v, o))); this._dirty(); }
    invalidateFramebuffer() {} invalidateSubFramebuffer() {}
    getFragDataLocation(p, n) { return this._gl(OPN.getFragDataLocation, id(p), String(n)); }
    getIndexedParameter(t, i) { return this._gl(OPN.getIndexedParameter, t, i); }
    getSamplerParameter(s2, p) { return this._gl(OPN.getSamplerParameter, id(s2), p); }
    getInternalformatParameter(t, f, p) { return new Int32Array(this._gl(OPN.getInternalformatParameter, t, f, p)); }
    transformFeedbackVaryings(p, v, m) { this._gl(OPN.transformFeedbackVaryings, id(p), Array.from(v, String), m); }
    getTransformFeedbackVarying(p, i) { const o = this._gl(OPN.getTransformFeedbackVarying, id(p), i); return o ? new WebGLActiveInfo(o) : null; }
  }
  for (const n of SIMPLE2) {
    if (WebGL2RenderingContext.prototype.hasOwnProperty(n)) continue;
    const op = OPN[n];
    WebGL2RenderingContext.prototype[n] = function (...a) { return G.__N.gl(this._c, op, ...a.map(val)); };
  }
  for (const k of Object.keys(GLC2)) { WebGL2RenderingContext.prototype[k] = GLC2[k]; WebGL2RenderingContext[k] = GLC2[k]; }
  for (const k of Object.keys(GLC)) { WebGL2RenderingContext[k] = GLC[k]; }
  G.WebGL2RenderingContext = WebGL2RenderingContext; G.WebGLSampler = WebGLSampler; G.WebGLQuery = WebGLQuery;
  G.WebGLTransformFeedback = WebGLTransformFeedback; G.WebGLSync = WebGLSync; G.WebGLVertexArrayObject = WebGLVertexArrayObject;
  G.__ppMakeWebGL2 = (canvas, attrs) => { const g = new WebGL2RenderingContext(canvas, attrs); return g._c ? g : null; };

