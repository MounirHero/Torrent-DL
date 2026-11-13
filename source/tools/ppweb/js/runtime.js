// ppweb runtime: the page's world inside QuickJS. linkedom is the DOM (complete, standard), this file is the browser
// around it: window / location / history / storage / fetch / XHR / observers, the page scripts (classic, module,
// inserted later), events from the pad (click, focus, typing, keys) with their default actions (links, forms,
// checkboxes, labels), and the snapshot litehtml lays out (every element tagged data-ppid for the hit test).
// Natives (globalThis.__N, from ppweb_js.cpp): nav(url, how, body), req(id, method, url, body, headers), load(url),
// evalScript(code, url), evalModule(code, url), cookieGet(), cookieSet(s), storeGet(origin), storeSet(origin, json),
// urlChanged(url), title(t), log(s), dirty(), now().
(function () {
  'use strict';
  const G = globalThis;
  const N = G.__N;
  const parseHTML = G.__ppdom_parse;
  let W = null, D = null, PAGE_URL = 'about:blank', pageGen = 0;
  let idSeq = 1;
  const byId = new Map();
  let focused = null;
  let lastSelected = null;   // b51: the field a page select()-ed (execCommand('copy') copies it)
  let dirty = true;
  let internal = 0;                   // > 0 while the runtime itself edits the DOM (ids, values): not a page change
  const histStack = [];               // same-document entries (pushState)
  let histPos = -1;
  const pending = new Map();          // network requests waiting for the native side
  let reqSeq = 1;
  const doneScripts = new WeakSet();
  const wsMap = new Map();   // b51: open WebSockets by id
  let wsSeq = 1;
  const scriptQueue = [];
  let scriptBusy = false;

  const markDirty = () => { if (!dirty) { dirty = true; N.dirty(); } };
  // b52: canvas drawing changes only the picture: the native side repaints from the current layout (no DOM snapshot)
  G.__ppMarkDirty = () => { if (N.canvasDirty) N.canvasDirty(); else { dirty = true; N.dirty(); } };
  // geometry from litehtml (page coordinates) and the scroll / viewport the native side reports
  let geom = new Map();
  let scrollY = 0, viewW = 1280, viewH = 1024, pageH = 1024;
  const box = (el) => (el && el.__ppid ? geom.get(el.__ppid) : undefined);
  const log = (...a) => { try { N.log(a.map((x) => (typeof x === 'string' ? x : (x && x.stack) ? String(x) + ' ' + x.stack : JSON.stringify(x))).join(' ')); } catch (e) { N.log(String(a)); } };
  let BASE_URL = '';   // <base href>, when the page has one
  const resolve = (u) => { try { return new URL(String(u), BASE_URL || PAGE_URL).href; } catch (e) { return String(u); } };

  // ---------------------------------------------------------------- location / history
  function makeLocation() {
    const L = {};
    const cur = () => new URL(PAGE_URL);
    for (const k of ['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin'])
      Object.defineProperty(L, k, {
        get: () => cur()[k],
        set: (v) => { const u = cur(); u[k] = v; if (k === 'hash') { PAGE_URL = u.href; N.urlChanged(PAGE_URL); fire(W, 'hashchange'); } else L.assign(u.href); },
        enumerable: true,
      });
    Object.defineProperty(L, 'href', { get: () => PAGE_URL, set: (v) => L.assign(v), enumerable: true });
    L.assign = (u) => {
      const t = resolve(u);
      const a = new URL(t), b = new URL(PAGE_URL);
      if (a.href.split('#')[0] === b.href.split('#')[0] && a.hash) { PAGE_URL = t; N.urlChanged(t); fire(W, 'hashchange'); return; }   // same page, new anchor
      N.nav(t, 0, '');
    };
    L.replace = (u) => N.nav(resolve(u), 1, '');
    L.reload = () => N.nav(PAGE_URL, 2, '');
    L.toString = () => PAGE_URL;
    L.ancestorOrigins = [];
    return L;
  }
  function makeHistory() {
    const H = {
      get length() { return Math.max(1, histStack.length); },
      get state() { return histPos >= 0 ? histStack[histPos].state : null; },
      scrollRestoration: 'auto',
      pushState(state, _t, url) {
        const t = url == null ? PAGE_URL : resolve(url);
        histStack.splice(histPos + 1); histStack.push({ url: t, state }); histPos = histStack.length - 1;
        PAGE_URL = t; N.urlChanged(t);
      },
      replaceState(state, _t, url) {
        const t = url == null ? PAGE_URL : resolve(url);
        if (histPos < 0) { histStack.push({ url: t, state }); histPos = 0; } else histStack[histPos] = { url: t, state };
        PAGE_URL = t; N.urlChanged(t);
      },
      back() { G.__pp.back(); }, forward() { G.__pp.forward(); }, go(n) { if (n < 0) G.__pp.back(); else if (n > 0) G.__pp.forward(); else N.nav(PAGE_URL, 2, ''); },
    };
    return H;
  }

  // ---------------------------------------------------------------- storage (per origin, saved by the native side)
  function makeStorage(persist) {
    let origin = '';
    let data = {};
    const flush = () => { if (persist && origin) N.storeSet(origin, JSON.stringify(data)); };
    const S = {
      _load(o) { origin = o; data = {}; if (persist) { try { data = JSON.parse(N.storeGet(o) || '{}') || {}; } catch (e) { data = {}; } } },
      getItem: (k) => (Object.prototype.hasOwnProperty.call(data, String(k)) ? data[String(k)] : null),
      setItem: (k, v) => { data[String(k)] = String(v); flush(); },
      removeItem: (k) => { delete data[String(k)]; flush(); },
      clear: () => { data = {}; flush(); },
      key: (i) => Object.keys(data)[i] || null,
      get length() { return Object.keys(data).length; },
    };
    return new Proxy(S, {
      get: (t, k) => (k in t ? t[k] : typeof k === 'string' ? t.getItem(k) : undefined),
      set: (t, k, v) => { if (k in t) t[k] = v; else t.setItem(k, v); return true; },
      deleteProperty: (t, k) => { t.removeItem(k); return true; },
    });
  }
  const localStorage = makeStorage(true), sessionStorage = makeStorage(false);

  // ---------------------------------------------------------------- network (asynchronous: the native side answers)
  class Headers {
    constructor(init) { this._m = new Map(); if (init) { if (init instanceof Headers) init.forEach((v, k) => this.set(k, v)); else if (Array.isArray(init)) for (const [k, v] of init) this.append(k, v); else for (const k of Object.keys(init)) this.set(k, init[k]); } }
    append(k, v) { k = String(k).toLowerCase(); this._m.set(k, this._m.has(k) ? this._m.get(k) + ', ' + v : String(v)); }
    set(k, v) { this._m.set(String(k).toLowerCase(), String(v)); }
    get(k) { const v = this._m.get(String(k).toLowerCase()); return v === undefined ? null : v; }
    has(k) { return this._m.has(String(k).toLowerCase()); }
    delete(k) { this._m.delete(String(k).toLowerCase()); }
    forEach(f, t) { for (const [k, v] of this._m) f.call(t, v, k, this); }
    entries() { return this._m.entries(); } keys() { return this._m.keys(); } values() { return this._m.values(); }
    [Symbol.iterator]() { return this._m.entries(); }
  }
  const parseRawHeaders = (raw) => { const h = new Headers(); for (const ln of String(raw || '').split(/\r?\n/)) { const i = ln.indexOf(':'); if (i > 0 && !/^HTTP\//i.test(ln)) h.append(ln.slice(0, i).trim(), ln.slice(i + 1).trim()); } return h; };
  const hdrText = (h) => { let s = ''; (h instanceof Headers ? h : new Headers(h || {})).forEach((v, k) => { s += k + ': ' + v + '\r\n'; }); return s; };
  function bodyText(b) {
    if (b == null) return '';
    if (typeof b === 'string') return b;
    if (b instanceof URLSearchParams) return b.toString();
    if (b && b._ppform) return b._encode();
    if (b instanceof ArrayBuffer || ArrayBuffer.isView(b)) { const u = ArrayBuffer.isView(b) ? new Uint8Array(b.buffer, b.byteOffset, b.byteLength) : new Uint8Array(b); let s = ''; for (let i = 0; i < u.length; i++) s += String.fromCharCode(u[i]); return s; }
    if (G.__ppNetDebug) log('request body of an unknown kind: ' + Object.prototype.toString.call(b) + ' ' + (b && b.constructor && b.constructor.name) + ' keys ' + Object.keys(b || {}).slice(0, 8).join(','));
    return String(b);
  }
  function nativeRequest(method, url, body, headers, bin) {
    if (G.__ppNetDebug && /youtubei/.test(url)) { const lim = Error.stackTraceLimit; Error.stackTraceLimit = 100; const st = String(new Error().stack); Error.stackTraceLimit = lim;
      log('nativeRequest ' + method + ' ' + url.slice(0, 50) + ' body ' + typeof body + ' ' + String(body).length + ' | stackTraceLimit was ' + lim + ' | stack ' + st.replace(/https:\/\/[^ )]*\//g, '').replace(/\n\s*/g, ' < ').slice(0, 1400)); }
    return new Promise((res, rej) => { const id = reqSeq++; pending.set(id, { res, rej, gen: pageGen }); N.req(id, method, url, body, headers, !!bin); });
  }
  // b51: multipart/form-data - fields and files; the body as a "binary string" (one char per byte)
  const utf8bin = (s) => unescape(encodeURIComponent(String(s)));
  function multipart(entries) {
    const boundary = '----ppweb' + Math.random().toString(36).slice(2) + Date.now().toString(36);
    let out = '';
    for (const [k, v] of entries) {
      out += '--' + boundary + '\r\n';
      if (v && v._ppfile) {
        out += 'Content-Disposition: form-data; name="' + utf8bin(k).replace(/"/g, '%22') + '"; filename="' + utf8bin(v.name).replace(/"/g, '%22') + '"\r\n';
        out += 'Content-Type: ' + (v.type || 'application/octet-stream') + '\r\n\r\n';
        const u = new Uint8Array(v._buf); let t = ''; for (let i = 0; i < u.length; i += 8192) t += String.fromCharCode.apply(null, u.subarray(i, i + 8192)); out += t;
      } else {
        out += 'Content-Disposition: form-data; name="' + utf8bin(k).replace(/"/g, '%22') + '"\r\n\r\n' + utf8bin(v);
      }
      out += '\r\n';
    }
    out += '--' + boundary + '--\r\n';
    return { body: out, ctype: 'multipart/form-data; boundary=' + boundary };
  }
  class Response {
    constructor(body, init) { init = init || {};
      if (body instanceof ArrayBuffer || ArrayBuffer.isView(body)) { const u = ArrayBuffer.isView(body) ? new Uint8Array(body.buffer, body.byteOffset, body.byteLength) : new Uint8Array(body); let t = ''; for (let i = 0; i < u.length; i += 8192) t += String.fromCharCode.apply(null, u.subarray(i, i + 8192)); body = t; this._bin = true; }
      this._b = body == null ? '' : String(body); this.status = init.status === undefined ? 200 : init.status; this.statusText = init.statusText || '';
      this.ok = this.status >= 200 && this.status < 300; this.headers = init.headers instanceof Headers ? init.headers : new Headers(init.headers); this.url = init.url || ''; this.redirected = false; this.type = 'basic'; this.bodyUsed = false; }
    _t() { if (!this._bin) return this._b; const u = new Uint8Array(this._b.length); for (let i = 0; i < u.length; i++) u[i] = this._b.charCodeAt(i) & 255; return new G.TextDecoder().decode(u); }   // b51: bytes -> UTF-8 text
    text() { this.bodyUsed = true; return Promise.resolve(this._t()); }
    json() { this.bodyUsed = true; try { return Promise.resolve(JSON.parse(this._t())); } catch (e) { return Promise.reject(e); } }
    arrayBuffer() { const src = this._bin ? this._b : unescape(encodeURIComponent(this._b)); const u = new Uint8Array(src.length); for (let i = 0; i < u.length; i++) u[i] = src.charCodeAt(i) & 255; return Promise.resolve(u.buffer); }   // b51: text is UTF-8 bytes
    blob() { return Promise.resolve(new G.Blob([this._b], { type: this.headers.get('content-type') || '' })); }
    clone() { const r = new Response(this._b, this); r._bin = this._bin; return r; }
  }
  // b52: as in browsers, a Request's members are prototype getters (spreading a Request copies nothing - YouTube's
  // player spreads its options) and .body is a stream of the body's bytes; fetch reads the internal body
  const bodyBytes = (b) => { if (b == null) return null; if (b instanceof Uint8Array) return b; if (b instanceof ArrayBuffer) return new Uint8Array(b); if (ArrayBuffer.isView(b)) return new Uint8Array(b.buffer, b.byteOffset, b.byteLength);
    const t = typeof b === 'string' ? b : (b instanceof URLSearchParams) ? b.toString() : null; if (t === null) return null; return G.TextEncoder ? new G.TextEncoder().encode(t) : null; };
  class Request {
    constructor(u, o) {
      o = o || {};
      let base = null;
      if (u instanceof Request) { base = u; u = u.url; }
      this._url = resolve(u);
      this._method = String(o.method || (base ? base.method : 'GET')).toUpperCase();
      this._headers = new Headers(o.headers !== undefined ? o.headers : base ? base.headers : undefined);
      this._body = o.body !== undefined ? o.body : base ? base._body : null;
      this._credentials = o.credentials || (base ? base.credentials : 'same-origin');
      this._signal = o.signal || (base ? base.signal : null);
      this._cache = o.cache || 'default'; this._mode = o.mode || 'cors'; this._redirect = o.redirect || 'follow'; this._referrer = o.referrer || 'about:client';
      this.bodyUsed = false;
      if (G.__ppNetDebug && /youtubei/.test(this._url)) { const h = o.headers; log('Request(' + this._url.slice(0, 60) + ') init keys [' + Object.keys(o).join(',') + '] body ' + Object.prototype.toString.call(o.body) + ' len ' + (o.body && o.body.length) +
        ' | headers ' + Object.prototype.toString.call(h) + ' ctor ' + (h && h.constructor && h.constructor.name) + ' ours ' + (h instanceof Headers) + ' keys [' + (h ? Object.keys(h).slice(0, 6).join(',') : '') + '] | stack ' + String(new Error().stack).replace(/https:\/\/[^ )]*\//g, '').slice(0, 500)); }
    }
    get url() { return this._url; } get method() { return this._method; } get headers() { return this._headers; } get credentials() { return this._credentials; }
    get signal() { return this._signal; } get cache() { return this._cache; } get mode() { return this._mode; } get redirect() { return this._redirect; } get referrer() { return this._referrer; }
    get destination() { return ''; } get integrity() { return ''; } get keepalive() { return false; } get duplex() { return 'half'; }
    get body() {
      const b = this._body; if (b == null) return null;
      if (typeof b.getReader === 'function') return b;
      const bytes = bodyBytes(b); if (!bytes || !G.ReadableStream) return null;
      return new G.ReadableStream({ start(c) { c.enqueue(bytes); c.close(); } });
    }
    clone() { return new Request(this); }
    text() { this.bodyUsed = true; return Promise.resolve(bodyText(this._body)); }
    json() { return this.text().then((t) => JSON.parse(t)); }
    arrayBuffer() { const b = bodyBytes(this._body); return Promise.resolve(b ? b.slice().buffer : new ArrayBuffer(0)); }
  }
  // b52: data: URLs are answered locally (as browsers do - YouTube checks fetch with one to detect tampering)
  function dataUrlResponse(u) {
    const m = /^data:([^,]*?)(;base64)?,(.*)$/s.exec(u);
    if (!m) return Promise.reject(new TypeError('Failed to fetch'));
    let bin;
    try { bin = m[2] ? G.atob(decodeURIComponent(m[3])) : unescape(encodeURIComponent(decodeURIComponent(m[3]))); } catch (e) { return Promise.reject(new TypeError('Failed to fetch')); }
    const u8 = new Uint8Array(bin.length); for (let i = 0; i < bin.length; i++) u8[i] = bin.charCodeAt(i) & 255;
    const resp = new Response(u8.buffer, { status: 200, headers: { 'content-type': m[1] || 'text/plain;charset=US-ASCII' }, url: u });
    return Promise.resolve(resp);
  }
  function fetch(input, opt) {
    let r = input instanceof Request ? input : new Request(input, opt);
    // b52: a Request's own internal url / method / headers / body, never properties a page redefined on the object
    if (input instanceof Request && opt) r = new Request(input, opt);
    const iurl = r._url !== undefined ? r._url : r.url;
    if (/^data:/i.test(iurl)) return dataUrlResponse(iurl);
    if (r._url !== undefined && (r.url !== r._url || r.method !== r._method || r.headers !== r._headers)) { const c = Object.create(Request.prototype); Object.assign(c, { _url: r._url, _method: r._method, _headers: r._headers, _body: r._body, _credentials: r._credentials, _signal: r._signal }); r = c; }
    if (r.signal && r.signal.aborted) return Promise.reject(new G.DOMException('Aborted', 'AbortError'));
    const rb = (opt && opt.body) != null ? opt.body : (r._body !== undefined ? r._body : r.body);   // b52: the internal body
    // b52: a ReadableStream body (YouTube's requests): read it to the end, then send its bytes
    if (G.__ppNetDebug && rb && typeof rb.getReader === 'function') { const src = rb._src || {}; log('stream body for ' + r.url.slice(0, 80) + ' | source keys ' + Object.keys(src).join(',') + ' | start: ' + String(src.start || '').slice(0, 160) + ' | pull: ' + String(src.pull || '').slice(0, 160) + ' | init keys ' + Object.keys(opt || {}).join(',') + ' | headers ' + hdrText(r.headers).replace(/\r\n/g, '; ').slice(0, 200)); }
    if (rb && typeof rb.getReader === 'function' && !rb._ppform) {
      const rd = rb.getReader(); const parts = [];
      const enc = G.TextEncoder ? new G.TextEncoder() : null;
      const pump = () => rd.read().then(({ value, done }) => {
        if (done) {
          let n = 0; for (const p of parts) n += p.length; const all = new Uint8Array(n); let o = 0; for (const p of parts) { all.set(p, o); o += p.length; }
          const o2 = Object.assign({}, opt || {}); o2.body = all; o2.headers = r.headers; o2.method = r.method; if (r.signal) o2.signal = r.signal;
          return fetch(r.url, o2);
        }
        if (value != null) parts.push(typeof value === 'string' ? (enc ? enc.encode(value) : new Uint8Array(Array.from(unescape(encodeURIComponent(value)), (c) => c.charCodeAt(0)))) : value instanceof Uint8Array ? value : ArrayBuffer.isView(value) ? new Uint8Array(value.buffer, value.byteOffset, value.byteLength) : new Uint8Array(value));
        return pump();
      });
      return pump();
    }
    let pbody = null, pbin = false;
    if (rb && rb._ppform && rb._l.some((e) => e[1] && e[1]._ppfile)) { const m = multipart(rb._l); pbody = m.body; pbin = true; r.headers.set('content-type', m.ctype); }
    else if (rb && rb._ppfile) { const u = new Uint8Array(rb._buf); let t = ''; for (let i = 0; i < u.length; i += 8192) t += String.fromCharCode.apply(null, u.subarray(i, i + 8192)); pbody = t; pbin = true; if (!r.headers.has('content-type')) r.headers.set('content-type', rb.type || 'application/octet-stream'); }
    else if (rb && rb._ppform && !r.headers.has('content-type')) r.headers.set('content-type', 'application/x-www-form-urlencoded;charset=UTF-8');
    return nativeRequest(r.method, r.url, pbody !== null ? pbody : bodyText(rb), hdrText(r.headers), pbin).then((x) => {
      if (!x.status) throw new TypeError('Failed to fetch');
      const resp = new Response(x.body, { status: x.status, headers: parseRawHeaders(x.headers), url: x.url || r.url });   // x.body: an ArrayBuffer
      resp.redirected = !!x.url && x.url !== r.url;
      return resp;
    });
  }
  class XMLHttpRequest {
    constructor() { this.readyState = 0; this.status = 0; this.statusText = ''; this.responseText = ''; this.response = ''; this.responseType = ''; this.responseURL = ''; this._h = new Headers(); this._rh = new Headers(); this._l = {}; this.timeout = 0; this.withCredentials = false; this.upload = { addEventListener() {}, removeEventListener() {} }; }
    open(m, u, a) { this._m = String(m || 'GET').toUpperCase(); this._u = resolve(u); this.readyState = 1; this._ev('readystatechange'); }
    setRequestHeader(k, v) { this._h.append(k, v); }
    getResponseHeader(k) { return this._rh.get(k); }
    getAllResponseHeaders() { let s = ''; this._rh.forEach((v, k) => { s += k + ': ' + v + '\r\n'; }); return s; }
    overrideMimeType() {}
    abort() { this._aborted = true; this.readyState = 0; this._ev('abort'); }
    addEventListener(t, f) { (this._l[t] = this._l[t] || []).push(f); }
    removeEventListener(t, f) { if (this._l[t]) this._l[t] = this._l[t].filter((x) => x !== f); }
    dispatchEvent(e) { this._ev(e.type); return true; }
    _ev(t) { const e = { type: t, target: this, currentTarget: this, loaded: this.responseText.length, total: this.responseText.length, lengthComputable: true };
      const h = this['on' + t]; if (typeof h === 'function') try { h.call(this, e); } catch (x) { log('xhr handler', x); }
      for (const f of this._l[t] || []) try { f.call(this, e); } catch (x) { log('xhr listener', x); } }
    send(b) {
      this._ev('loadstart');
      let pbody = null, pbin = false;
      if (b && b._ppform && b._l.some((e) => e[1] && e[1]._ppfile)) { const m = multipart(b._l); pbody = m.body; pbin = true; this._h.set('content-type', m.ctype); }
      else if (b && b._ppform && !this._h.has('content-type')) this._h.set('content-type', 'application/x-www-form-urlencoded;charset=UTF-8');
      nativeRequest(this._m, this._u, pbody !== null ? pbody : bodyText(b), hdrText(this._h), pbin).then((x) => {
        if (this._aborted) return;
        this.status = x.status; this.statusText = x.status ? 'OK' : ''; this.responseURL = x.url || this._u; this._rh = parseRawHeaders(x.headers);
        const bytes = x.body instanceof ArrayBuffer ? x.body : new ArrayBuffer(0);   // b51: the bytes as they came
        this.responseText = (this.responseType === '' || this.responseType === 'text' || this.responseType === 'json' || this.responseType === 'document') ? new G.TextDecoder().decode(bytes) : '';
        if (this.responseType === 'json') { try { this.response = JSON.parse(this.responseText); } catch (e) { this.response = null; } }
        else if (this.responseType === 'arraybuffer') this.response = bytes;
        else if (this.responseType === 'blob') this.response = new G.Blob([bytes]);
        else if (this.responseType === 'document') { try { this.response = parseHTML(this.responseText).document; } catch (e) { this.response = null; } }
        else this.response = this.responseText;
        this.readyState = 2; this._ev('readystatechange'); this.readyState = 3; this._ev('readystatechange');
        this.readyState = 4; this._ev('readystatechange');
        this._ev(x.status ? 'load' : 'error'); this._ev('loadend');
      });
    }
  }
  XMLHttpRequest.UNSENT = 0; XMLHttpRequest.OPENED = 1; XMLHttpRequest.HEADERS_RECEIVED = 2; XMLHttpRequest.LOADING = 3; XMLHttpRequest.DONE = 4;

  class FormData {
    constructor(form) { this._ppform = true; this._l = []; if (form) for (const [k, v] of formEntries(form, null)) this._l.push([k, v]); }
    append(k, v, fname) { if (v && (v._ppfile || v instanceof G.Blob)) { const f = v._ppfile ? v : new G.File([v], fname || 'blob', { type: v.type }); this._l.push([String(k), f]); } else this._l.push([String(k), String(v)]); }
    set(k, v, fname) { this.delete(k); this.append(k, v, fname); }
    get(k) { const p = this._l.find((x) => x[0] === k); return p ? p[1] : null; } getAll(k) { return this._l.filter((x) => x[0] === k).map((x) => x[1]); }
    has(k) { return this._l.some((x) => x[0] === k); } delete(k) { this._l = this._l.filter((x) => x[0] !== k); }
    entries() { return this._l[Symbol.iterator](); } [Symbol.iterator]() { return this._l[Symbol.iterator](); }
    forEach(f) { for (const [k, v] of this._l) f(v, k, this); }
    _encode() { return new URLSearchParams(this._l.map(([k, v]) => [k, v && v._ppfile ? v.name : v])).toString(); }
  }
  class AbortSignal { constructor() { this.aborted = false; this.reason = undefined; this._l = []; this.onabort = null; } addEventListener(t, f) { if (t === 'abort') this._l.push(f); } removeEventListener() {} throwIfAborted() { if (this.aborted) throw this.reason; } static timeout() { return new AbortSignal(); } static any() { return new AbortSignal(); } }
  class AbortController { constructor() { this.signal = new AbortSignal(); } abort(r) { const s = this.signal; if (s.aborted) return; s.aborted = true; s.reason = r || new G.DOMException('Aborted', 'AbortError'); for (const f of s._l) try { f({ type: 'abort' }); } catch (e) {} if (s.onabort) try { s.onabort({ type: 'abort' }); } catch (e) {} } }

  // ---------------------------------------------------------------- observers and the small things pages expect
  const ioList = new Set();
  class IntersectionObserver {
    // b51: against the real viewport - the geometry of the last layout and the scroll position; an element without a
    // place yet (not laid out) counts as visible once, so lazy content still starts
    constructor(cb, opt) { this._cb = cb; this._t = new Map(); this.root = (opt && opt.root) || null; this.rootMargin = (opt && opt.rootMargin) || '0px';
      const th = opt && opt.threshold; this.thresholds = Array.isArray(th) ? th : [th || 0]; const m = /(-?\d+)(px|%)?/.exec(this.rootMargin); this._m = m ? (m[2] === '%' ? viewH * (+m[1]) / 100 : +m[1]) : 0; }
    observe(el) { if (this._t.has(el)) return; this._t.set(el, undefined); ioList.add(this); G.setTimeout(() => this._check(), 0); }
    unobserve(el) { this._t.delete(el); } disconnect() { this._t.clear(); ioList.delete(this); } takeRecords() { return []; }
    _check() {
      const out = [];
      const top = scrollY - this._m, bot = scrollY + viewH + this._m;
      for (const [el, was] of this._t) {
        if (!el.isConnected) continue;
        const g = box(el);
        let vis, ratio;
        if (!g) { vis = was === undefined; ratio = vis ? 1 : 0; if (was !== undefined) continue; }
        else { const a = Math.max(g.y, top), z = Math.min(g.y + g.h, bot); const inter = Math.max(0, z - a); ratio = g.h > 0 ? inter / g.h : (g.y >= top && g.y <= bot ? 1 : 0); vis = ratio > 0 || (g.h === 0 && g.y >= top && g.y <= bot); }
        if (vis === was) continue;
        this._t.set(el, vis);
        const r = g ? { x: g.x, y: g.y - scrollY, top: g.y - scrollY, left: g.x, width: g.w, height: g.h, right: g.x + g.w, bottom: g.y - scrollY + g.h } : { x: 0, y: 0, top: 0, left: 0, width: 0, height: 0, right: 0, bottom: 0 };
        out.push({ target: el, isIntersecting: vis, intersectionRatio: ratio, boundingClientRect: r, intersectionRect: vis ? r : { x: 0, y: 0, top: 0, left: 0, width: 0, height: 0, right: 0, bottom: 0 }, rootBounds: { x: 0, y: 0, top: 0, left: 0, width: viewW, height: viewH, right: viewW, bottom: viewH }, time: N.now() });
      }
      if (out.length) try { this._cb(out, this); } catch (e) { log('IntersectionObserver callback', e); }
    }
  }
  class ResizeObserver { constructor(cb) { this._cb = cb; } observe(el) { G.setTimeout(() => { try { this._cb([{ target: el, contentRect: { x: 0, y: 0, width: 1280, height: 720, top: 0, left: 0, right: 1280, bottom: 720 } }], this); } catch (e) {} }, 0); } unobserve() {} disconnect() {} }
  class PerformanceObserver { constructor() {} observe() {} disconnect() {} static get supportedEntryTypes() { return []; } }
  const matchMedia = (q) => { q = String(q); let m = false;
    const w = /\((min|max)-width:\s*(\d+)px\)/.exec(q); if (w) m = w[1] === 'min' ? 1280 >= +w[2] : 1280 <= +w[2];
    if (/prefers-color-scheme:\s*dark/.test(q)) m = true; if (/prefers-reduced-motion:\s*reduce/.test(q)) m = true; if (/\(hover:\s*hover\)|\(pointer:\s*fine\)/.test(q)) m = true;
    return { matches: m, media: q, onchange: null, addListener() {}, removeListener() {}, addEventListener() {}, removeEventListener() {}, dispatchEvent() { return true; } }; };
  function getComputedStyle(el) {
    const st = (el && el.style) || {};
    const tag = el && el.tagName ? el.tagName.toLowerCase() : '';
    const block = /^(div|p|section|article|header|footer|main|nav|ul|ol|li|form|h[1-6]|table|body|html|aside|figure)$/.test(tag);
    const css = { display: st.display || (tag === 'script' || tag === 'style' || tag === 'template' ? 'none' : block ? 'block' : 'inline'), visibility: st.visibility || 'visible', opacity: st.opacity || '1', position: st.position || 'static' };
    return new Proxy({ getPropertyValue: (p) => (st.getPropertyValue ? st.getPropertyValue(p) : '') || css[p] || '' }, { get: (t, k) => (k in t ? t[k] : (typeof k === 'string' ? (st[k] || css[k] || '') : undefined)) });
  }
  const rect = function () { const g = box(this); const x = g ? g.x : 0, y = g ? g.y - scrollY : 0, w = g ? g.w : 0, h = g ? g.h : 0;
    return { x, y, top: y, left: x, width: w, height: h, right: x + w, bottom: y + h, toJSON() { return this; } }; };

  // ---------------------------------------------------------------- events
  function mkEvent(type, init, kind) {
    const C = (kind && W[kind]) || W.Event;
    let e;
    try { e = new C(type, Object.assign({ bubbles: true, cancelable: true, composed: true }, init || {})); }
    catch (x) { e = new W.Event(type, { bubbles: true, cancelable: true }); }
    if (init) for (const k of Object.keys(init)) { if (!(k in e)) try { e[k] = init[k]; } catch (x) {} }
    return e;
  }
  function fire(target, type, init, kind) { if (!target) return true; const e = mkEvent(type, init, kind); try { return target.dispatchEvent(e) !== false && !e.defaultPrevented; } catch (x) { log('event ' + type, x); return true; } }
  const focusable = (el) => el && el.tagName && (/^(INPUT|TEXTAREA|SELECT|BUTTON)$/.test(el.tagName) || (el.tagName === 'A' && el.hasAttribute('href')) || el.hasAttribute('tabindex') || el.getAttribute('contenteditable') === 'true' || el.getAttribute('contenteditable') === '');
  function setFocus(el) {
    if (el === focused) return;
    const old = focused;
    if (old) { fire(old, 'blur', { bubbles: false, relatedTarget: el }, 'FocusEvent'); fire(old, 'focusout', { relatedTarget: el }, 'FocusEvent'); }
    focused = el || null;
    if (el) { fire(el, 'focus', { bubbles: false, relatedTarget: old }, 'FocusEvent'); fire(el, 'focusin', { relatedTarget: old }, 'FocusEvent'); }
    markDirty();
  }
  const editable = (el) => el && ((el.tagName === 'INPUT' && !/^(button|submit|reset|checkbox|radio|image|file|hidden|range|color)$/i.test(el.getAttribute('type') || 'text')) || el.tagName === 'TEXTAREA' || el.getAttribute('contenteditable') === 'true' || el.getAttribute('contenteditable') === '');

  // ---------------------------------------------------------------- forms
  function formOf(el) { const id = el.getAttribute && el.getAttribute('form'); if (id) return D.getElementById(id); return el.closest ? el.closest('form') : null; }
  function formEntries(form, submitter) {
    const out = [];
    for (const el of form.querySelectorAll('input, select, textarea, button')) {
      const name = el.getAttribute('name');
      if (!name || el.hasAttribute('disabled')) continue;
      const t = (el.getAttribute('type') || '').toLowerCase();
      if (el.tagName === 'BUTTON' || t === 'submit' || t === 'image' || t === 'button' || t === 'reset') { if (el === submitter) out.push([name, el.getAttribute('value') || '']); continue; }
      if ((t === 'checkbox' || t === 'radio') && !(el.checked || el.hasAttribute('checked'))) continue;
      if (t === 'file') { const fl = el.__ppfiles || []; if (!fl.length) out.push([name, new G.File([], '', { type: 'application/octet-stream' })]); for (const f of fl) out.push([name, f]); continue; }
      if (el.tagName === 'SELECT') { const o = el.querySelector('option[selected]') || el.querySelector('option'); if (o) out.push([name, o.getAttribute('value') != null ? o.getAttribute('value') : o.textContent]); continue; }
      out.push([name, el.tagName === 'TEXTAREA' ? (el.value != null ? el.value : el.textContent) : (el.value != null ? el.value : el.getAttribute('value') || '')]);
    }
    return out;
  }
  // b51: saved logins - the form's user name (the text / email field before the password) and its password
  function loginOf(form) {
    const pw = form.querySelector('input[type=password]');
    if (!pw) return null;
    const fields = Array.from(form.querySelectorAll('input')).filter((i) => /^(text|email|tel|)$/i.test(i.getAttribute('type') || '') && !i.hasAttribute('hidden'));
    const user = fields.filter((i) => (i.compareDocumentPosition ? i.compareDocumentPosition(pw) & 4 : true)).pop() || fields[0] || null;
    return { pw, user };
  }
  function saveLogin(form) {
    try { const l = loginOf(form); if (!l || !l.pw.value) return; N.pwSave(new URL(PAGE_URL).origin, l.user ? String(l.user.value || '') : '', String(l.pw.value)); } catch (e) {}
  }
  function fillLogins() {
    let saved = null;
    try { saved = N.pwGet(new URL(PAGE_URL).origin); } catch (e) {}
    if (!saved) return;
    for (const form of D.querySelectorAll('form')) {
      const l = loginOf(form);
      if (!l || l.pw.value) continue;
      const set = (el, v) => { let d = null; for (let p = Object.getPrototypeOf(el); p && !d; p = Object.getPrototypeOf(p)) d = Object.getOwnPropertyDescriptor(p, 'value'); if (d && d.set) d.set.call(el, v); else el.value = v; fire(el, 'input'); fire(el, 'change'); };
      if (l.user && saved.user && !l.user.value) set(l.user, saved.user);
      set(l.pw, saved.pass);
    }
  }
  function submitForm(form, submitter) {
    saveLogin(form);   // b51 (also when the page then handles the submit itself)
    if (!fire(form, 'submit', { submitter }, 'SubmitEvent')) return;     // the page handles it (preventDefault)
    const method = ((submitter && submitter.getAttribute('formmethod')) || form.getAttribute('method') || 'get').toLowerCase();
    const action = resolve((submitter && submitter.getAttribute('formaction')) || form.getAttribute('action') || PAGE_URL);
    const ents = formEntries(form, submitter);
    const enctype = ((submitter && submitter.getAttribute('formenctype')) || form.getAttribute('enctype') || '').toLowerCase();
    if (method === 'post' && (enctype.indexOf('multipart') >= 0 || ents.some((e) => e[1] && e[1]._ppfile && e[1].size))) { const m = multipart(ents); N.navBin(action, m.body, m.ctype); return; }   // b51
    const q = new URLSearchParams(ents.map(([k, v]) => [k, v && v._ppfile ? v.name : v])).toString();
    if (method === 'post') N.nav(action, 3, q);
    else { const u = new URL(action); u.search = q ? '?' + q : ''; u.hash = ''; N.nav(u.href, 0, ''); }
  }

  // ---------------------------------------------------------------- scripts
  const isJs = (s) => { const t = (s.getAttribute('type') || '').trim().toLowerCase(); return !t || t === 'module' || /^(text|application)\/(x-)?(java|ecma)script$/.test(t) || t === 'text/babel' ? t : null; };
  function runScript(s) {
    if (doneScripts.has(s)) return;
    doneScripts.add(s);
    const t = isJs(s);
    if (t === null) return;
    if (s.hasAttribute('nomodule')) return;   // a modern runtime: the module twin runs
    const src = s.getAttribute('src');
    const url = src ? resolve(src) : PAGE_URL;
    let code = src ? N.load(url) : s.textContent;
    if (code == null) { fire(s, 'error', { bubbles: false }); return; }
    const prev = D.currentScript;
    try { Object.defineProperty(D, 'currentScript', { value: t === 'module' ? null : s, configurable: true, writable: true }); } catch (e) {}
    const ok = t === 'module' ? N.evalModule(code, url) : N.evalScript(code, url);
    if (G.__ppFlushWrite) G.__ppFlushWrite();   // what it document.write()-ed, after it
    try { Object.defineProperty(D, 'currentScript', { value: prev || null, configurable: true, writable: true }); } catch (e) {}
    if (src) fire(s, ok ? 'load' : 'error', { bubbles: false });
  }
  function pumpScripts() {   // scripts inserted by other scripts, in insertion order, outside the inserting script
    if (scriptBusy) return;
    scriptBusy = true;
    try { while (scriptQueue.length) runScript(scriptQueue.shift()); } finally { scriptBusy = false; }
  }
  function mediaify(el) {   // b51: the media API on one <video> / <audio>
    if (!el || el.__ppmedia || !/^(VIDEO|AUDIO)$/.test(el.tagName || '') || !G.__ppMediaInstall) return;
    el.__ppmedia = true;
    G.__ppMediaInstall(el);
    if (el.hasAttribute('autoplay')) G.setTimeout(() => { try { el.play(); } catch (e) {} }, 0);
  }
  function watchInserted(node) {
    if (!node || node.nodeType !== 1) return;
    if (/^(VIDEO|AUDIO)$/.test(node.tagName)) mediaify(node); else if (node.querySelectorAll) for (const m of node.querySelectorAll('video,audio')) mediaify(m);
    if (node.tagName === 'SCRIPT') { if (!doneScripts.has(node)) { scriptQueue.push(node); G.setTimeout(pumpScripts, 0); } return; }
    if (node.querySelectorAll) for (const s of node.querySelectorAll('script')) if (!doneScripts.has(s)) { scriptQueue.push(s); G.setTimeout(pumpScripts, 0); }
  }

  // ---------------------------------------------------------------- the page
  const WIN_KEYS = ['document', 'Node', 'Element', 'HTMLElement', 'Text', 'Comment', 'DocumentFragment', 'Event', 'CustomEvent', 'EventTarget', 'MutationObserver',
    'HTMLDocument', 'Document', 'DOMParser', 'Range', 'TreeWalker', 'NodeFilter', 'ShadowRoot', 'CharacterData', 'customElements', 'HTMLTemplateElement',
    'HTMLInputElement', 'HTMLFormElement', 'HTMLAnchorElement', 'HTMLImageElement', 'HTMLScriptElement', 'HTMLStyleElement', 'HTMLDivElement', 'HTMLButtonElement',
    'HTMLSelectElement', 'HTMLTextAreaElement', 'HTMLCanvasElement', 'HTMLVideoElement', 'HTMLAudioElement', 'HTMLIFrameElement', 'SVGElement', 'Attr',
    'InputEvent', 'KeyboardEvent', 'MouseEvent', 'FocusEvent', 'UIEvent', 'PointerEvent', 'Image', 'NamedNodeMap', 'DOMTokenList', 'XMLSerializer'];
  const def = (k, v) => { try { Object.defineProperty(G, k, { value: v, writable: true, configurable: true, enumerable: true }); } catch (e) { try { G[k] = v; } catch (x) {} } };
  function install(win, doc) {
    for (const k of WIN_KEYS) { try { if (win[k] !== undefined) G[k] = win[k]; } catch (e) {} }
    // b52: every DOM interface linkedom has (HTML*Element, SVG*, DocumentType ...), not only the fixed list - sites patch them
    for (const k of Object.getOwnPropertyNames(win)) {
      if (G[k] !== undefined || !/^[A-Z]/.test(k)) continue;
      let v; try { v = win[k]; } catch (e) { continue; }
      if (typeof v === 'function' && /^(HTML|SVG|Document|Node|Element|Character|Shadow|Text|Comment|Attr|Named|Range|Tree|Event|Custom|DOM|Mutation|XML|Image)/.test(k)) { try { G[k] = v; } catch (e) {} }
    }
    // b52: the Window interface (polyfills patch Window.prototype: its own prototype object, never Object.prototype)
    if (typeof G.Window !== 'function') {
      const Win = function Window() { throw new TypeError('Illegal constructor'); };
      const own = Object.getPrototypeOf(G);
      Win.prototype = Object.create(own); Win.prototype.constructor = Win;
      // the event methods live on Window.prototype (as in browsers) and call the runtime's window implementation
      for (const m of ['addEventListener', 'removeEventListener', 'dispatchEvent']) {
        const impl = G[m];
        if (typeof impl === 'function') Object.defineProperty(Win.prototype, m, { value: function (...a) { return impl.apply(this === Win.prototype ? G : this, a); }, writable: true, configurable: true });
      }
      def('Window', Win);
      try { Object.setPrototypeOf(G, Win.prototype); } catch (e) {}
    }
    // Range (linkedom makes ranges but does not expose the interface)
    if (!G.Range && doc.createRange) { try { const R = doc.createRange().constructor; if (typeof R === 'function') def('Range', R); } catch (e) {} }
    // the node interfaces linkedom has none of
    { const CD = G.CharacterData || win.CharacterData || G.Text;
      if (!G.CDATASection && G.Text) def('CDATASection', class CDATASection extends G.Text {});
      if (!G.ProcessingInstruction && CD) def('ProcessingInstruction', class ProcessingInstruction extends CD {});
      if (!G.DocumentType && win.DocumentType) def('DocumentType', win.DocumentType); }
    G.document = doc;
    // b52: new Audio(src) (HTML: an <audio> element with preload auto and that src)
    if (typeof G.Audio !== 'function') { const A = function Audio(src) { const el = doc.createElement('audio'); el.setAttribute('preload', 'auto'); if (src !== undefined) el.setAttribute('src', String(src)); return el; };
      if (G.HTMLAudioElement) A.prototype = G.HTMLAudioElement.prototype; def('Audio', A); }
    // b52: the UI Events constructors linkedom lacks (MouseEvent & co.), with the spec's fields and defaults
    {
      const Base = G.Event || win.Event;
      const mk = (name, parent, fields) => {
        if (G[name]) return G[name];
        const P = parent || Base;
        const C = class extends P { constructor(type, init) { super(type, init); const o = init || {}; for (const k in fields) { try { Object.defineProperty(this, k, { value: o[k] !== undefined ? o[k] : fields[k], writable: true, configurable: true, enumerable: true }); } catch (e) {} } } };
        Object.defineProperty(C, 'name', { value: name });
        def(name, C); return C;
      };
      const UIE = mk('UIEvent', Base, { view: null, detail: 0, which: 0 });
      const mouse = { screenX: 0, screenY: 0, clientX: 0, clientY: 0, pageX: 0, pageY: 0, offsetX: 0, offsetY: 0, movementX: 0, movementY: 0, ctrlKey: false, shiftKey: false, altKey: false, metaKey: false, button: 0, buttons: 0, relatedTarget: null };
      const ME = mk('MouseEvent', UIE, mouse);
      if (ME.prototype && !ME.prototype.getModifierState) ME.prototype.getModifierState = function () { return false; };
      mk('PointerEvent', ME, Object.assign({ pointerId: 1, width: 1, height: 1, pressure: 0, tangentialPressure: 0, tiltX: 0, tiltY: 0, twist: 0, pointerType: 'mouse', isPrimary: true }, mouse));
      mk('WheelEvent', ME, Object.assign({ deltaX: 0, deltaY: 0, deltaZ: 0, deltaMode: 0 }, mouse));
      mk('DragEvent', ME, Object.assign({ dataTransfer: null }, mouse));
      mk('KeyboardEvent', UIE, { key: '', code: '', location: 0, ctrlKey: false, shiftKey: false, altKey: false, metaKey: false, repeat: false, isComposing: false, charCode: 0, keyCode: 0 });
      mk('FocusEvent', UIE, { relatedTarget: null });
      mk('InputEvent', UIE, { data: null, inputType: '', isComposing: false, dataTransfer: null });
      mk('CompositionEvent', UIE, { data: '' });
      mk('TouchEvent', UIE, { touches: [], targetTouches: [], changedTouches: [], ctrlKey: false, shiftKey: false, altKey: false, metaKey: false });
      mk('AnimationEvent', Base, { animationName: '', elapsedTime: 0, pseudoElement: '' });
      mk('TransitionEvent', Base, { propertyName: '', elapsedTime: 0, pseudoElement: '' });
      mk('ProgressEvent', Base, { lengthComputable: false, loaded: 0, total: 0 });
      mk('MessageEvent', Base, { data: null, origin: '', lastEventId: '', source: null, ports: [] });
      mk('ErrorEvent', Base, { message: '', filename: '', lineno: 0, colno: 0, error: null });
      mk('PopStateEvent', Base, { state: null }); mk('HashChangeEvent', Base, { oldURL: '', newURL: '' });
      mk('PageTransitionEvent', Base, { persisted: false }); mk('StorageEvent', Base, { key: null, oldValue: null, newValue: null, url: '', storageArea: null });
      mk('SubmitEvent', Base, { submitter: null }); mk('PromiseRejectionEvent', Base, { promise: null, reason: undefined });
      mk('ClipboardEvent', Base, { clipboardData: null }); mk('SecurityPolicyViolationEvent', Base, {});
    }
    // b52: IDL placement. linkedom keeps standard members on its own intermediate classes (ParentNode between Node and
    // Element). Browsers - and the polyfills that patch them (ShadyDOM / Polymer) - have Node's members on Node.prototype
    // and ParentNode's on Element / Document / DocumentFragment. A patch on Node.prototype hidden by ParentNode's copy left
    // ShadyDOM and the page seeing two different trees. Node's members: one dispatcher on Node.prototype (to linkedom's
    // most specific implementation for the node); ParentNode's: copied onto the standard prototypes.
    {
      const NodeP = win.Node && win.Node.prototype;
      const NODE_NAMES = ['childNodes', 'firstChild', 'lastChild', 'previousSibling', 'nextSibling', 'parentNode', 'parentElement', 'nodeValue', 'textContent',
        'hasChildNodes', 'getRootNode', 'contains', 'insertBefore', 'appendChild', 'replaceChild', 'removeChild', 'normalize', 'cloneNode', 'isConnected',
        'isEqualNode', 'isSameNode', 'compareDocumentPosition'];
      const leafs = ['Element', 'HTMLElement', 'Document', 'DocumentFragment', 'ShadowRoot', 'CharacterData', 'Text', 'Comment', 'Attr', 'DocumentType', 'HTMLTemplateElement', 'SVGElement']
        .map(k => win[k] && win[k].prototype).filter(Boolean);
      if (NodeP) for (const name of NODE_NAMES) {
        const impls = new Map();
        for (const L0 of leafs) for (let P = L0; P && P !== NodeP; P = Object.getPrototypeOf(P)) { const d = Object.getOwnPropertyDescriptor(P, name); if (d && !impls.has(P)) impls.set(P, d); }
        if (!impls.size) continue;
        const base = Object.getOwnPropertyDescriptor(NodeP, name);
        const pick = (o) => { for (let P = Object.getPrototypeOf(o); P && P !== NodeP; P = Object.getPrototypeOf(P)) { const d = impls.get(P); if (d) return d; } return base; };
        const sample = impls.values().next().value;
        try {
          if (typeof sample.value === 'function') Object.defineProperty(NodeP, name, { value: function (...a) { const d = pick(this); return d && d.value ? d.value.apply(this, a) : undefined; }, writable: true, configurable: true });
          else Object.defineProperty(NodeP, name, { get() { const d = pick(this); return d ? (d.get ? d.get.call(this) : d.value) : undefined; }, set(v) { const d = pick(this); if (d && d.set) d.set.call(this, v); }, configurable: true, enumerable: true });
          for (const P of impls.keys()) delete P[name];
        } catch (e) {}
      }
      // ParentNode's members onto the interfaces that have them in browsers
      for (const k of ['Element', 'Document', 'DocumentFragment']) {
        const S = win[k] && win[k].prototype; if (!S || !NodeP) continue;
        for (let P = Object.getPrototypeOf(S); P && P !== NodeP; P = Object.getPrototypeOf(P))
          for (const n of Object.getOwnPropertyNames(P)) { if (n === 'constructor' || Object.prototype.hasOwnProperty.call(S, n)) continue; const d = Object.getOwnPropertyDescriptor(P, n); try { Object.defineProperty(S, n, d); } catch (e) {} }
      }
    }
    // b52: templates hold their nodes in their (inert) content. The page's own templates settle at once (before scripts
    // define elements); innerHTML with templates in it parses in the inert document and is imported, so only elements
    // outside templates upgrade - as in browsers (Polymer parses template.content, then stamps clones of it).
    {
      try { for (const t of Array.from(doc.querySelectorAll('template'))) t.content; } catch (e) {}
      const EP = win.Element && win.Element.prototype;
      let Q = EP, d = null; for (; Q && !d; Q = Object.getPrototypeOf(Q)) d = Object.getOwnPropertyDescriptor(Q, 'innerHTML');
      if (EP && d && d.set && !d.set.__pp) {
        const set0 = d.set;
        const setter = function (html) {
          const str = String(html == null ? '' : html);
          if (this.__ppRawInnerHTML || this.localName === 'template' || str.indexOf('<template') < 0 || !this.ownerDocument) return set0.call(this, str);
          const tc = this.ownerDocument.createElement('template');
          tc.innerHTML = str;                                   // parsed in the inert document, nested templates settled
          set0.call(this, '');
          this.appendChild(this.ownerDocument.importNode(tc.content, true));
        };
        setter.__pp = true;
        try { Object.defineProperty(EP, 'innerHTML', { get: d.get, set: setter, configurable: true, enumerable: !!d.enumerable }); } catch (e) {}
      }
    }
    // b52: linkedom's query methods destructure `this`: a call that reaches them detached (seen inside YouTube's app, from a
    // native callback) searches the document instead of throwing (defensive - noted in the handoff to find the origin)
    for (const C of [win.Element, win.Document, win.DocumentFragment]) {
      const P = C && C.prototype; if (!P) continue;
      for (const m of ['querySelector', 'querySelectorAll', 'getElementsByClassName', 'getElementsByTagName', 'getElementById']) {
        // the method lives on a base class (linkedom's ParentNode mixin): wrap it where it is defined
        for (let Q = P; Q && Q !== Object.prototype; Q = Object.getPrototypeOf(Q)) {
          const d = Object.getOwnPropertyDescriptor(Q, m); if (!d) continue;
          if (typeof d.value !== 'function' || d.value.__ppSafe) break;
          const orig = d.value; const w = function (...a) { return orig.apply(this == null ? doc : this, a); }; w.__ppSafe = true;
          try { Object.defineProperty(Q, m, { value: w, writable: true, configurable: true }); } catch (e) {}
          break;
        }
      }
    }
    // b52: document.implementation (Web Components polyfills build an inert document with it)
    if (!doc.implementation || typeof doc.implementation.createHTMLDocument !== 'function') {
      const impl = {
        createHTMLDocument(t) { return new win.DOMParser().parseFromString('<!DOCTYPE html><html><head><title>' + String(t == null ? '' : t).replace(/</g, '&lt;') + '</title></head><body></body></html>', 'text/html'); },
        createDocument() { return impl.createHTMLDocument(''); },
        createDocumentType(n, p, s2) { return { nodeType: 10, name: n, publicId: p || '', systemId: s2 || '' }; },
        hasFeature() { return true; },
      };
      try { Object.defineProperty(doc, 'implementation', { value: impl, configurable: true }); } catch (e) {}
      try { if (win.Document && !('implementation' in win.Document.prototype)) Object.defineProperty(win.Document.prototype, 'implementation', { get: () => impl, configurable: true }); } catch (e) {}
    }
    // b52: HTMLElement has no static observedAttributes in browsers: linkedom's getter-only one breaks subclasses that assign it
    for (const C of [win.HTMLElement, win.Element]) {
      if (!C) continue;
      for (let K = C; K && K !== Function.prototype; K = Object.getPrototypeOf(K)) {
        const d = Object.getOwnPropertyDescriptor(K, 'observedAttributes');
        if (d && d.get && !d.set) { let v; try { v = d.get.call(C); } catch (e) { v = []; } try { Object.defineProperty(K, 'observedAttributes', { value: v || [], writable: true, configurable: true }); } catch (e) {} }
      }
    }
    G.window = G; G.self = G; G.top = G; G.parent = G; G.globalThis = G; G.frames = G; G.opener = null; G.frameElement = null; G.name = '';
    def('location', makeLocation()); def('history', makeHistory());
    try { Object.defineProperty(doc, 'location', { get: () => G.location, configurable: true }); } catch (e) {}
    try { Object.defineProperty(doc, 'defaultView', { get: () => G, configurable: true }); } catch (e) {}
    try { Object.defineProperty(doc, 'activeElement', { get: () => focused || doc.body, configurable: true }); } catch (e) {}
    try { Object.defineProperty(doc, 'cookie', { get: () => N.cookieGet(), set: (v) => N.cookieSet(String(v)), configurable: true }); } catch (e) {}
    try { Object.defineProperty(doc, 'readyState', { value: 'loading', writable: true, configurable: true }); } catch (e) {}
    try { Object.defineProperty(doc, 'visibilityState', { value: 'visible', configurable: true }); Object.defineProperty(doc, 'hidden', { value: false, configurable: true }); } catch (e) {}
    try { Object.defineProperty(doc, 'referrer', { value: '', configurable: true }); Object.defineProperty(doc, 'domain', { get: () => new URL(PAGE_URL).hostname, configurable: true }); } catch (e) {}
    doc.hasFocus = () => true;
    // text selection: none on a pad, but frameworks ask (React's select / focus plugins)
    const selection = { rangeCount: 0, anchorNode: null, anchorOffset: 0, focusNode: null, focusOffset: 0, isCollapsed: true, type: 'None',
      removeAllRanges() {}, addRange() {}, removeRange() {}, getRangeAt() { return doc.createRange ? doc.createRange() : null; }, collapse() {}, collapseToEnd() {}, collapseToStart() {},
      extend() {}, selectAllChildren() {}, setBaseAndExtent() {}, containsNode() { return false; }, toString() { return ''; }, empty() {} };
    doc.getSelection = () => selection;
    G.getSelection = () => selection;
    // b51: copy / cut / paste: the field the page selected (sites copy from a hidden textarea they select())
    doc.execCommand = (cmd) => {
      cmd = String(cmd).toLowerCase();
      const el = lastSelected || focused;
      const val = el ? (el.value != null ? String(el.value) : el.textContent) : '';
      if (cmd === 'copy' || cmd === 'cut') { const ev = mkEvent(cmd, { clipboardData: { setData: (t, v) => N.clipSet(String(v)), getData: () => '' } }); fire(el || doc.body, cmd); if (val) N.clipSet(val); if (cmd === 'cut' && el && el.value != null) { el.value = ''; fire(el, 'input'); } return true; }
      if (cmd === 'paste' && el && editable(el)) { G.__pp.type((el.value || '') + N.clipGet(), false); return true; }
      if (cmd === 'inserttext' && el && editable(el)) return true;
      return false;
    };
    doc.queryCommandSupported = (c) => /^(copy|cut|paste)$/i.test(String(c));
    doc.queryCommandEnabled = () => true;
    doc.elementFromPoint = () => doc.body;
    G.localStorage = localStorage; G.sessionStorage = sessionStorage;
    try { def('indexedDB', G.__ppMakeIDB(N, new URL(PAGE_URL).origin)); } catch (e) { log('indexedDB', e); }   // b51
    // b51: Cache API (real, on disk) + a service worker that registers (no interception)
    try { def('caches', G.__ppMakeCaches(N, new URL(PAGE_URL).origin, (buf, init) => new Response(buf, init), resolve, (r) => fetch(r))); } catch (e) { log('caches', e); }
    const o = new URL(PAGE_URL).origin; localStorage._load(o); sessionStorage._load(o);
    G.fetch = fetch; G.Headers = Headers; G.Request = Request; G.Response = Response; G.XMLHttpRequest = XMLHttpRequest; G.FormData = FormData;
    G.AbortController = AbortController; G.AbortSignal = AbortSignal;
    G.IntersectionObserver = IntersectionObserver; G.ResizeObserver = ResizeObserver; G.PerformanceObserver = PerformanceObserver;
    G.matchMedia = matchMedia; G.getComputedStyle = getComputedStyle;
    def('navigator', { userAgent: 'Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36 PSPlay-ppweb/2', platform: 'Linux x86_64',
      language: 'it-IT', languages: ['it-IT', 'it', 'en-US', 'en'], onLine: true, cookieEnabled: true, hardwareConcurrency: 4, maxTouchPoints: 0, vendor: 'Google Inc.', appName: 'Netscape', appVersion: '5.0',
      doNotTrack: null, webdriver: false, userAgentData: { brands: [{ brand: 'Chromium', version: '124' }], mobile: false, platform: 'Linux', getHighEntropyValues: () => Promise.resolve({}) },
      clipboard: { writeText: (t) => { N.clipSet(String(t)); return Promise.resolve(); }, readText: () => Promise.resolve(N.clipGet()),   // b51: PS Play's clipboard
        write: (items) => { try { const it = items && items[0]; if (it && it.getType) return it.getType('text/plain').then((b) => b.text()).then((t) => N.clipSet(t)); } catch (e) {} return Promise.resolve(); },
        read: () => Promise.resolve([]), addEventListener() {}, removeEventListener() {} }, sendBeacon: () => true, mediaDevices: undefined, serviceWorker: G.__ppMakeServiceWorker ? G.__ppMakeServiceWorker(resolve) : undefined,
      permissions: { query: () => Promise.resolve({ state: 'denied' }) }, storage: { estimate: () => Promise.resolve({ quota: 0, usage: 0 }) }, connection: { effectiveType: '4g', downlink: 10, saveData: false } });
    G.screen = { width: 1920, height: 1080, availWidth: 1920, availHeight: 1080, colorDepth: 24, pixelDepth: 24, orientation: { type: 'landscape-primary', angle: 0, addEventListener() {} } };
    for (const [k, f] of [['innerWidth', () => viewW], ['innerHeight', () => viewH], ['outerWidth', () => viewW], ['outerHeight', () => viewH], ['scrollX', () => 0], ['scrollY', () => scrollY], ['pageXOffset', () => 0], ['pageYOffset', () => scrollY]])
      try { Object.defineProperty(G, k, { get: f, set() {}, configurable: true }); } catch (e) {}
    G.devicePixelRatio = 1;
    G.scrollTo = G.scroll = (a, b) => N.scrollTo(typeof a === 'object' && a ? (a.top || 0) : (b || 0));
    G.scrollBy = (a, b) => N.scrollTo(scrollY + (typeof a === 'object' && a ? (a.top || 0) : (b || 0)));
    G.focus = () => {}; G.blur = () => {}; G.print = () => {}; G.stop = () => {}; G.close = () => {};
    G.alert = (m) => log('alert: ' + m); G.confirm = (m) => { log('confirm: ' + m); return true; }; G.prompt = () => null;
    G.open = (u, target) => { if (u) N.nav(resolve(u), target === '_self' || target === '_top' ? 0 : 6, ''); return null; };   // b51: a new tab
    G.postMessage = (data) => G.setTimeout(() => { const e = mkEvent('message', { data, origin: new URL(PAGE_URL).origin, source: G }, 'MessageEvent'); try { winTarget.dispatchEvent(e); } catch (x) {} if (typeof G.onmessage === 'function') try { G.onmessage(e); } catch (x) {} }, 0);
    G.requestAnimationFrame = (f) => G.setTimeout(() => f(N.now()), 16); G.cancelAnimationFrame = (i) => G.clearTimeout(i);
    G.requestIdleCallback = (f) => G.setTimeout(() => f({ didTimeout: false, timeRemaining: () => 10 }), 1); G.cancelIdleCallback = (i) => G.clearTimeout(i);
    G.queueMicrotask = G.queueMicrotask || ((f) => Promise.resolve().then(f));
    { const P = {}; const old = G.performance || {}; for (const k of ['mark', 'measure', 'clearMarks', 'clearMeasures']) P[k] = typeof old[k] === 'function' ? old[k].bind(old) : () => {};
      P.now = () => N.now(); P.timeOrigin = Date.now() - N.now(); def('performance', P); }
    G.performance.getEntriesByType = () => []; G.performance.getEntriesByName = () => []; G.performance.getEntries = () => []; G.performance.timing = { navigationStart: Date.now() };
    if (!G.crypto) def('crypto', {}); G.crypto.getRandomValues = (a) => { for (let i = 0; i < a.length; i++) a[i] = Math.floor(Math.random() * 4294967296); return a; };
    if (G.__ppSubtle) G.crypto.subtle = G.__ppSubtle;   // b51
    G.crypto.randomUUID = () => 'xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx'.replace(/[xy]/g, (c) => { const r = (Math.random() * 16) | 0; return (c === 'x' ? r : (r & 3) | 8).toString(16); });
    G.CSS = { supports: () => false, escape: (s) => String(s).replace(/[^a-zA-Z0-9_-]/g, (c) => '\\' + c) };
    if (G.Element) { G.Element.prototype.getBoundingClientRect = rect; G.Element.prototype.getClientRects = function () { return box(this) ? [rect.call(this)] : []; };
      G.Element.prototype.scrollIntoView = function () { const g = box(this); if (g) N.scrollTo(Math.max(0, g.y - 20)); };
      G.Element.prototype.focus = function () { setFocus(this); }; G.Element.prototype.blur = function () { if (focused === this) setFocus(null); };
      G.Element.prototype.click = function () { G.__pp._activate(this); };
      // sizes and offsets from the layout (the root element: the viewport / the page)
      const isRoot = (el) => el === doc.documentElement || el === doc.body;
      const gdef = (k, f) => { try { Object.defineProperty(G.Element.prototype, k, { get() { return f(this, box(this)); }, set() {}, configurable: true }); } catch (e) {} };
      gdef('offsetWidth', (el, g) => (g ? g.w : 0)); gdef('offsetHeight', (el, g) => (g ? g.h : 0));
      gdef('clientWidth', (el, g) => (isRoot(el) ? viewW : g ? g.w : 0)); gdef('clientHeight', (el, g) => (isRoot(el) ? viewH : g ? g.h : 0));
      gdef('scrollWidth', (el, g) => (isRoot(el) ? viewW : g ? g.w : 0)); gdef('scrollHeight', (el, g) => (isRoot(el) ? pageH : g ? g.h : 0));
      gdef('offsetTop', (el, g) => { if (!g) return 0; const p = el.parentElement && box(el.parentElement); return p ? g.y - p.y : g.y; });
      gdef('offsetLeft', (el, g) => { if (!g) return 0; const p = el.parentElement && box(el.parentElement); return p ? g.x - p.x : g.x; });
      gdef('clientTop', () => 0); gdef('clientLeft', () => 0); gdef('scrollLeft', () => 0);
      try { Object.defineProperty(G.Element.prototype, 'scrollTop', { get() { return isRoot(this) ? scrollY : 0; }, set(v) { if (isRoot(this)) N.scrollTo(+v || 0); }, configurable: true }); } catch (e) {}
      G.Element.prototype.scrollTo = G.Element.prototype.scroll = function (a, b) { if (isRoot(this)) N.scrollTo(typeof a === 'object' && a ? (a.top || 0) : (b || 0)); };
      G.Element.prototype.scrollBy = function () {};
      if (!('offsetParent' in G.Element.prototype)) Object.defineProperty(G.Element.prototype, 'offsetParent', { get() { return this.parentElement; }, configurable: true });
      if (!G.Element.prototype.animate) G.Element.prototype.animate = () => ({ finished: Promise.resolve(), cancel() {}, play() {}, pause() {}, addEventListener() {}, onfinish: null });
      if (!G.Element.prototype.requestSubmit) G.Element.prototype.requestSubmit = function (s) { submitForm(this, s || null); };
      if (!G.Element.prototype.submit) G.Element.prototype.submit = function () { submitForm(this, null); };
      if (!G.Element.prototype.reportValidity) { G.Element.prototype.reportValidity = () => true; G.Element.prototype.checkValidity = () => true; G.Element.prototype.setCustomValidity = () => {}; }
      if (!G.Element.prototype.attachShadow) G.Element.prototype.attachShadow = function () { const f = doc.createElement('div'); f.setAttribute('data-pp-shadow', ''); this.appendChild(f); return f; };
      // b51: <canvas> 2D (canvas.js + Cairo); other elements keep an inert getContext
      if (!G.Element.prototype.getContext) G.Element.prototype.getContext = () => null;
      if (G.HTMLCanvasElement && G.__ppCanvasInstall) G.__ppCanvasInstall(G.HTMLCanvasElement.prototype);
      // b51: <video> / <audio> play in the page (media.js + ppweb_media.cpp); other elements keep an inert play()
      G.Element.prototype.play = function () { return Promise.resolve(); };
      G.Element.prototype.pause = () => {}; G.Element.prototype.load = () => {};
      // linkedom gives <video> / <audio> the generic element class: the media API goes on each such element instead
      // (parsed, created with createElement, or inserted through innerHTML), and instanceof works by tag name
      const mk = (re) => { const F = function () {}; Object.defineProperty(F, Symbol.hasInstance, { value: (o) => !!(o && o.tagName && re.test(o.tagName)) }); return F; };
      G.HTMLMediaElement = mk(/^(VIDEO|AUDIO)$/); G.HTMLVideoElement = mk(/^VIDEO$/); G.HTMLAudioElement = mk(/^AUDIO$/);
      const ce = doc.createElement.bind(doc);
      doc.createElement = (t, o) => { const e = ce(t, o); if (/^(video|audio)$/i.test(String(t))) mediaify(e); return e; };
    }
    // the reflected properties frameworks read (linkedom leaves some empty): React decides "a text field" from .type
    const prop = (C, k, get, set) => { if (!C || !C.prototype) return; try { Object.defineProperty(C.prototype, k, { get, set: set || function () {}, configurable: true }); } catch (e) {} };
    const IN = G.HTMLInputElement, TA = G.HTMLTextAreaElement, SE = G.HTMLSelectElement, BU = G.HTMLButtonElement;
    prop(IN, 'type', function () { const t = this.getAttribute('type'); return t ? t.toLowerCase() : 'text'; }, function (v) { this.setAttribute('type', String(v)); });
    prop(BU, 'type', function () { const t = this.getAttribute('type'); return t ? t.toLowerCase() : 'submit'; }, function (v) { this.setAttribute('type', String(v)); });
    for (const C of [IN, TA, SE, BU]) {
      prop(C, 'name', function () { return this.getAttribute('name') || ''; }, function (v) { this.setAttribute('name', String(v)); });
      prop(C, 'disabled', function () { return this.hasAttribute('disabled'); }, function (v) { if (v) this.setAttribute('disabled', ''); else this.removeAttribute('disabled'); });
      prop(C, 'form', function () { return formOf(this); });
      if (C) { C.prototype.checkValidity = () => true; C.prototype.reportValidity = () => true; C.prototype.setCustomValidity = () => {}; }
      prop(C, 'validity', function () { return { valid: true, valueMissing: false, typeMismatch: false, patternMismatch: false, tooLong: false, tooShort: false, customError: false }; });
      prop(C, 'labels', function () { const id = this.getAttribute('id'); return id ? Array.from(doc.querySelectorAll('label[for="' + id + '"]')) : []; });
    }
    for (const C of [IN, TA]) {
      prop(C, 'placeholder', function () { return this.getAttribute('placeholder') || ''; }, function (v) { this.setAttribute('placeholder', String(v)); });
      prop(C, 'defaultValue', function () { return this.getAttribute('value') || ''; }, function (v) { this.setAttribute('value', String(v)); });
      prop(C, 'selectionStart', function () { return String(this.value || '').length; });
      prop(C, 'selectionEnd', function () { return String(this.value || '').length; });
      prop(C, 'selectionDirection', function () { return 'none'; });
      if (C) { C.prototype.setSelectionRange = function () { lastSelected = this; }; C.prototype.select = function () { lastSelected = this; }; C.prototype.setRangeText = function (t) { this.value = String(t); }; }
      prop(C, 'readOnly', function () { return this.hasAttribute('readonly'); });
      prop(C, 'maxLength', function () { const m = this.getAttribute('maxlength'); return m ? +m : -1; });
    }
    prop(IN, 'checked', function () { return this.__ppchecked !== undefined ? this.__ppchecked : this.hasAttribute('checked'); }, function (v) { this.__ppchecked = !!v; });
    prop(IN, 'defaultChecked', function () { return this.hasAttribute('checked'); }, function (v) { if (v) this.setAttribute('checked', ''); else this.removeAttribute('checked'); });
    prop(IN, 'files', function () { return new G.FileList(this.__ppfiles || []); }, function (v) { this.__ppfiles = v ? Array.from(v) : []; });
    prop(IN, 'valueAsNumber', function () { return parseFloat(this.value); });
    if (SE) {   // <select>: options, selectedIndex, value
      prop(SE, 'options', function () { return Array.from(this.querySelectorAll('option')); });
      prop(SE, 'selectedOptions', function () { return Array.from(this.querySelectorAll('option')).filter((o) => o.selected); });
      prop(SE, 'selectedIndex', function () { const os = Array.from(this.querySelectorAll('option')); const i = os.findIndex((o) => o.selected); return i >= 0 ? i : (os.length ? 0 : -1); },
        function (i) { Array.from(this.querySelectorAll('option')).forEach((o, k) => { o.selected = k === i; }); });
      prop(SE, 'value', function () { const os = this.options; const o = os[this.selectedIndex]; return o ? o.value : ''; },
        function (v) { for (const o of this.querySelectorAll('option')) o.selected = o.value === String(v); });
      prop(SE, 'type', function () { return this.hasAttribute('multiple') ? 'select-multiple' : 'select-one'; });
      prop(SE, 'multiple', function () { return this.hasAttribute('multiple'); });
      prop(SE, 'length', function () { return this.querySelectorAll('option').length; });
    }
    if (G.HTMLOptionElement) {
      prop(G.HTMLOptionElement, 'value', function () { const v = this.getAttribute('value'); return v != null ? v : this.textContent; }, function (v) { this.setAttribute('value', String(v)); });
      prop(G.HTMLOptionElement, 'selected', function () { return this.__ppsel !== undefined ? this.__ppsel : this.hasAttribute('selected'); }, function (v) { this.__ppsel = !!v; if (v) this.setAttribute('selected', ''); else this.removeAttribute('selected'); });
      prop(G.HTMLOptionElement, 'text', function () { return this.textContent; });
      prop(G.HTMLOptionElement, 'index', function () { const s = this.closest('select'); return s ? Array.from(s.querySelectorAll('option')).indexOf(this) : 0; });
    }
    if (G.HTMLFormElement) {
      prop(G.HTMLFormElement, 'elements', function () { return Array.from(this.querySelectorAll('input,select,textarea,button')); });
      prop(G.HTMLFormElement, 'action', function () { return resolve(this.getAttribute('action') || PAGE_URL); }, function (v) { this.setAttribute('action', String(v)); });
      prop(G.HTMLFormElement, 'method', function () { return (this.getAttribute('method') || 'get').toLowerCase(); }, function (v) { this.setAttribute('method', String(v)); });
    }
    if (G.HTMLAnchorElement) for (const k of ['href', 'protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin'])
      prop(G.HTMLAnchorElement, k, function () { const h = this.getAttribute('href'); if (h == null) return ''; try { return new URL(h, PAGE_URL)[k]; } catch (e) { return k === 'href' ? h : ''; } },
        function (v) { if (k === 'href') this.setAttribute('href', String(v)); });
    if (G.HTMLImageElement) {
      // b51: pictures a script loads (new Image(), img.src = ...): fetched + decoded, load / error fire, natural size real
      const loadImg = (img) => {
        const src = img.getAttribute('src');
        if (!src || img.__ppsrc === src) return;
        img.__ppsrc = src; img.__ppimg = null; img.__ppdone = false;
        const done = (d) => { if (img.__ppsrc !== src) return; img.__ppimg = d; img.__ppdone = true; fire(img, d ? 'load' : 'error', { bubbles: false });
          const h = img['on' + (d ? 'load' : 'error')]; if (typeof h === 'function' && !img.__pphandlerfired) { /* on* is a listener already */ } markDirty(); };
        if (/^data:/i.test(src)) {
          const m = /^data:[^,]*?(;base64)?,(.*)$/i.exec(src);
          let bin = m ? (m[1] ? G.atob(m[2]) : decodeURIComponent(m[2])) : '';
          const u = new Uint8Array(bin.length); for (let i = 0; i < u.length; i++) u[i] = bin.charCodeAt(i) & 255;
          G.setTimeout(() => done(N.imgDecode(u.buffer)), 0);
        } else fetch(resolve(src)).then((r) => r.arrayBuffer()).then((ab) => done(N.imgDecode(ab))).catch(() => done(null));
      };
      G.__ppLoadImg = loadImg;
      try { const d = Object.getOwnPropertyDescriptor(G.HTMLImageElement.prototype, 'src') || Object.getOwnPropertyDescriptor(G.HTMLElement.prototype, 'src');
        Object.defineProperty(G.HTMLImageElement.prototype, 'src', { get() { const v = this.getAttribute('src'); return v ? resolve(v) : ''; }, set(v) { this.setAttribute('src', String(v)); loadImg(this); }, configurable: true }); } catch (e) {}
      prop(G.HTMLImageElement, 'complete', function () { return !this.getAttribute('src') || !!this.__ppdone || !this.__ppsrc; });
      prop(G.HTMLImageElement, 'naturalWidth', function () { return this.__ppimg ? this.__ppimg.w : +(this.getAttribute('width') || 0); });
      prop(G.HTMLImageElement, 'naturalHeight', function () { return this.__ppimg ? this.__ppimg.h : +(this.getAttribute('height') || 0); });
      prop(G.HTMLImageElement, 'width', function () { const a = this.getAttribute('width'); return a ? +a : this.__ppimg ? this.__ppimg.w : 0; }, function (v) { this.setAttribute('width', String(v)); });
      prop(G.HTMLImageElement, 'height', function () { const a = this.getAttribute('height'); return a ? +a : this.__ppimg ? this.__ppimg.h : 0; }, function (v) { this.setAttribute('height', String(v)); });
      prop(G.HTMLImageElement, 'currentSrc', function () { return resolve(this.getAttribute('src') || ''); });
      G.HTMLImageElement.prototype.decode = function () { return this.__ppdone || !this.getAttribute('src') ? Promise.resolve() : new Promise((res) => { this.addEventListener('load', () => res(), { once: true }); this.addEventListener('error', () => res(), { once: true }); }); };
    }
    G.Image = function (w, h) { const i = doc.createElement('img'); if (w) i.setAttribute('width', w); if (h) i.setAttribute('height', h); return i; };
    // b51: Blob / File with real bytes (an ArrayBuffer), FileReader, FileList
    const toBuf = (parts) => { const chunks = []; let n = 0;
      for (const p of parts || []) { let u; if (typeof p === 'string') { const s2 = utf8bin(p); u = new Uint8Array(s2.length); for (let i = 0; i < s2.length; i++) u[i] = s2.charCodeAt(i); }
        else if (p instanceof ArrayBuffer) u = new Uint8Array(p); else if (ArrayBuffer.isView(p)) u = new Uint8Array(p.buffer, p.byteOffset, p.byteLength); else if (p && p._buf) u = new Uint8Array(p._buf); else u = new Uint8Array(0);
        chunks.push(u); n += u.length; }
      const out = new Uint8Array(n); let o = 0; for (const c of chunks) { out.set(c, o); o += c.length; } return out.buffer; };
    class Blob { constructor(parts, o) { this._buf = toBuf(parts); this.type = (o && o.type) || ''; this.size = this._buf.byteLength; }
      get _s() { const u = new Uint8Array(this._buf); let t = ''; for (let i = 0; i < u.length; i += 8192) t += String.fromCharCode.apply(null, u.subarray(i, i + 8192)); return t; }
      arrayBuffer() { return Promise.resolve(this._buf.slice(0)); } text() { try { return Promise.resolve(decodeURIComponent(escape(this._s))); } catch (e) { return Promise.resolve(this._s); } }
      bytes() { return Promise.resolve(new Uint8Array(this._buf.slice(0))); } slice(a, b, t) { const r = new Blob([this._buf.slice(a || 0, b === undefined ? this.size : b)], { type: t || this.type }); return r; }
      stream() { return null; } }
    class File extends Blob { constructor(p, n, o) { super(p, o); this._ppfile = true; this.name = String(n || ''); this.lastModified = (o && o.lastModified) || Date.now(); this.webkitRelativePath = ''; } }
    class FileReader { constructor() { this.readyState = 0; this.result = null; this.error = null; this.onload = this.onloadend = this.onerror = this.onprogress = null; this._l = {}; }
      addEventListener(t, f) { (this._l[t] = this._l[t] || []).push(f); } removeEventListener() {}
      _done(r) { this.readyState = 2; this.result = r; const e = { type: 'load', target: this }; for (const k of ['load', 'loadend']) { if (this['on' + k]) try { this['on' + k](e); } catch (x) {} for (const f of this._l[k] || []) try { f(e); } catch (x) {} } }
      readAsArrayBuffer(b) { G.setTimeout(() => this._done(b && b._buf ? b._buf.slice(0) : new ArrayBuffer(0)), 0); }
      readAsText(b) { G.setTimeout(() => { let t = b && b._buf ? b._s : ''; try { t = decodeURIComponent(escape(t)); } catch (e) {} this._done(t); }, 0); }
      readAsBinaryString(b) { G.setTimeout(() => this._done(b && b._buf ? b._s : ''), 0); }
      readAsDataURL(b) { G.setTimeout(() => this._done('data:' + ((b && b.type) || 'application/octet-stream') + ';base64,' + G.btoa(b && b._buf ? b._s : '')), 0); }
      abort() {} }
    G.Blob = Blob; G.File = File; G.FileReader = FileReader;
    G.FileList = class FileList { constructor(a) { a.forEach((f, i) => { this[i] = f; }); this.length = a.length; } item(i) { return this[i] || null; } [Symbol.iterator]() { return Array.from({ length: this.length }, (_, i) => this[i])[Symbol.iterator](); } };
    G.TextEncoder = G.TextEncoder || class TextEncoder { encode(s) { s = unescape(encodeURIComponent(String(s))); const u = new Uint8Array(s.length); for (let i = 0; i < s.length; i++) u[i] = s.charCodeAt(i); return u; } get encoding() { return 'utf-8'; } };
    G.TextDecoder = class TextDecoder {   // b51: UTF-8 (and latin1) without a detour through escape()
      constructor(label) { this._l = String(label || 'utf-8').toLowerCase(); }
      get encoding() { return this._l === 'latin1' || this._l === 'iso-8859-1' ? 'windows-1252' : 'utf-8'; }
      decode(b) {
        if (!b) return '';
        const u = ArrayBuffer.isView(b) ? new Uint8Array(b.buffer, b.byteOffset, b.byteLength) : new Uint8Array(b);
        const parts = []; let out = [];
        const latin = this.encoding !== 'utf-8';
        for (let i = 0; i < u.length;) {
          let c = u[i++];
          if (!latin && c >= 0x80) {
            if (c >= 0xF0 && i + 2 < u.length + 0 && i + 2 <= u.length) { c = ((c & 7) << 18) | ((u[i] & 63) << 12) | ((u[i + 1] & 63) << 6) | (u[i + 2] & 63); i += 3; }
            else if (c >= 0xE0 && i + 1 < u.length + 1 && i + 1 <= u.length) { c = ((c & 15) << 12) | ((u[i] & 63) << 6) | (u[i + 1] & 63); i += 2; }
            else if (c >= 0xC0 && i < u.length + 1 && i <= u.length) { c = ((c & 31) << 6) | (u[i] & 63); i += 1; }
            else c = 0xFFFD;
          }
          if (c > 0xFFFF) { c -= 0x10000; out.push(0xD800 + (c >> 10), 0xDC00 + (c & 1023)); } else out.push(c);
          if (out.length >= 8192) { parts.push(String.fromCharCode.apply(null, out)); out = []; }
        }
        parts.push(String.fromCharCode.apply(null, out));
        let s = parts.join('');
        if (s.charCodeAt(0) === 0xFEFF) s = s.slice(1);
        return s;
      }
    };
    G.atob = G.atob || ((s) => { const t = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'; s = String(s).replace(/[^A-Za-z0-9+/]/g, ''); let o = '', v = 0, b = 0; for (const c of s) { v = (v << 6) | t.indexOf(c); b += 6; if (b >= 8) { b -= 8; o += String.fromCharCode((v >> b) & 255); } } return o; });
    G.btoa = G.btoa || ((s) => { const t = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'; s = String(s); let o = ''; for (let i = 0; i < s.length; i += 3) { const a = s.charCodeAt(i), b = s.charCodeAt(i + 1), c = s.charCodeAt(i + 2); o += t[a >> 2] + t[((a & 3) << 4) | (b >> 4 || 0)] + (isNaN(b) ? '=' : t[((b & 15) << 2) | (c >> 6 || 0)]) + (isNaN(c) ? '=' : t[c & 63]); } return o; });
    G.structuredClone = G.structuredClone || ((v) => JSON.parse(JSON.stringify(v)));
    // b51: NodeFilter - linkedom has createTreeWalker/createNodeIterator but not the NodeFilter constants, so YouTube's
    // webcomponents polyfill threw "NodeFilter is not defined". These are the standard values.
    if (!G.NodeFilter) {
      G.NodeFilter = {
        FILTER_ACCEPT: 1, FILTER_REJECT: 2, FILTER_SKIP: 3,
        SHOW_ALL: 0xFFFFFFFF, SHOW_ELEMENT: 1, SHOW_ATTRIBUTE: 2, SHOW_TEXT: 4, SHOW_CDATA_SECTION: 8,
        SHOW_ENTITY_REFERENCE: 16, SHOW_ENTITY: 32, SHOW_PROCESSING_INSTRUCTION: 64, SHOW_COMMENT: 128,
        SHOW_DOCUMENT: 256, SHOW_DOCUMENT_TYPE: 512, SHOW_DOCUMENT_FRAGMENT: 1024, SHOW_NOTATION: 2048,
      };
    }
    // b51: streams - sites like X probe ReadableStream at load; without it their whole bundle throws. These are
    // working minimal implementations (enqueue/read/close, a default reader, pipeThrough/pipeTo), enough for feature
    // detection and simple use; they are not a full WHATWG streams engine.
    if (!G.ReadableStream) {
      G.ReadableStream = class ReadableStream {
        constructor(src, strategy) { this._src = src || {}; this._q = []; this._closed = false; this._err = null; this._pulls = [];
          this.locked = false;
          const ctrl = { enqueue: (c) => { this._q.push(c); this._wake(); }, close: () => { this._closed = true; this._wake(); }, error: (e) => { this._err = e; this._wake(); }, get desiredSize() { return 1; } };
          this._ctrl = ctrl;
          try { if (typeof this._src.start === 'function') Promise.resolve(this._src.start(ctrl)).catch((e) => { this._err = e; this._wake(); }); } catch (e) { this._err = e; }
        }
        _wake() { const p = this._pulls.shift(); if (p) p(); }
        _pull() { if (typeof this._src.pull === 'function' && !this._closed) { try { Promise.resolve(this._src.pull(this._ctrl)); } catch (e) { this._err = e; } } }
        getReader() {
          if (this.locked) throw new TypeError('ReadableStream is locked'); this.locked = true; const self = this;
          return {
            read() { return new Promise((res, rej) => { const take = () => { if (self._err) return rej(self._err); if (self._q.length) return res({ value: self._q.shift(), done: false }); if (self._closed) return res({ value: undefined, done: true }); self._pulls.push(take); self._pull(); }; take(); }); },
            releaseLock() { self.locked = false; }, cancel(r) { self._closed = true; self._wake(); return Promise.resolve(); }, closed: Promise.resolve(),
          };
        }
        cancel() { this._closed = true; this._wake(); return Promise.resolve(); }
        pipeTo(dest) { const r = this.getReader(); const w = dest.getWriter ? dest.getWriter() : null; return new Promise((res, rej) => { const step = () => r.read().then(({ value, done }) => { if (done) { if (w) w.close(); return res(); } return (w ? w.write(value) : Promise.resolve()).then(step); }).catch(rej); step(); }); }
        pipeThrough(t) { if (t && t.writable && t.readable) { this.pipeTo(t.writable); return t.readable; } return this; }
        tee() { return [this, this]; }
        [Symbol.asyncIterator]() { const r = this.getReader(); return { next: () => r.read(), return: () => { r.releaseLock(); return Promise.resolve({ done: true }); } }; }
      };
      G.ReadableStream.prototype.values = G.ReadableStream.prototype[Symbol.asyncIterator];
    }
    if (!G.WritableStream) {
      G.WritableStream = class WritableStream {
        constructor(sink) { this._sink = sink || {}; this.locked = false; const ctrl = { error() {} };
          try { if (typeof this._sink.start === 'function') this._sink.start(ctrl); } catch (e) {} }
        getWriter() { if (this.locked) throw new TypeError('locked'); this.locked = true; const self = this;
          return { write: (c) => { try { return Promise.resolve(self._sink.write ? self._sink.write(c) : undefined); } catch (e) { return Promise.reject(e); } },
                   close: () => { try { return Promise.resolve(self._sink.close ? self._sink.close() : undefined); } catch (e) { return Promise.reject(e); } },
                   abort: () => Promise.resolve(), releaseLock() { self.locked = false; }, closed: Promise.resolve(), ready: Promise.resolve() }; }
        abort() { return Promise.resolve(); } close() { return Promise.resolve(); }
      };
    }
    if (!G.TransformStream) {
      G.TransformStream = class TransformStream {
        constructor(t) { t = t || {}; const q = []; let done = false; const waiters = [];
          const wake = () => { const w = waiters.shift(); if (w) w(); };
          const ctrl = { enqueue: (c) => { q.push(c); wake(); }, terminate: () => { done = true; wake(); }, error: () => { done = true; wake(); } };
          try { if (t.start) t.start(ctrl); } catch (e) {}
          this.readable = new G.ReadableStream({ pull(c) { if (q.length) c.enqueue(q.shift()); else if (done) c.close(); else waiters.push(() => { if (q.length) c.enqueue(q.shift()); else if (done) c.close(); }); } });
          this.writable = new G.WritableStream({ write(chunk) { try { return Promise.resolve(t.transform ? t.transform(chunk, ctrl) : ctrl.enqueue(chunk)); } catch (e) { return Promise.reject(e); } }, close() { try { if (t.flush) t.flush(ctrl); } catch (e) {} done = true; wake(); } });
        }
      };
    }
    G.ByteLengthQueuingStrategy = G.ByteLengthQueuingStrategy || class { constructor(o) { this.highWaterMark = (o && o.highWaterMark) || 1; } size(c) { return c && c.byteLength || 0; } };
    G.CountQueuingStrategy = G.CountQueuingStrategy || class { constructor(o) { this.highWaterMark = (o && o.highWaterMark) || 1; } size() { return 1; } };
    G.DOMException = G.DOMException || class DOMException extends Error { constructor(m, n) { super(m); this.name = n || 'Error'; } };
    G.Worker = class Worker { constructor() { this.onmessage = null; } postMessage() {} terminate() {} addEventListener() {} removeEventListener() {} };
    G.BroadcastChannel = class BroadcastChannel { postMessage() {} close() {} addEventListener() {} removeEventListener() {} };
    G.MessageChannel = class MessageChannel { constructor() { const a = { postMessage: (d) => G.setTimeout(() => { if (b.onmessage) b.onmessage({ data: d }); }, 0), start() {}, close() {}, addEventListener(t, f) { if (t === 'message') b.onmessage = f; } }; const b = { postMessage: (d) => G.setTimeout(() => { if (a.onmessage) a.onmessage({ data: d }); }, 0), start() {}, close() {}, addEventListener(t, f) { if (t === 'message') a.onmessage = f; } }; this.port1 = a; this.port2 = b; } };
    // b51: a real WebSocket (libcurl on the native side)
    class WebSocket {
      constructor(url, protocols) {
        let u = resolve(url); if (u.startsWith('http')) u = 'ws' + u.slice(4);
        this.url = u; this.readyState = 0; this.protocol = ''; this.extensions = ''; this.bufferedAmount = 0; this.binaryType = 'blob';
        this._l = {}; this.onopen = this.onmessage = this.onclose = this.onerror = null;
        this._id = wsSeq++; wsMap.set(this._id, this);
        N.wsOpen(this._id, u, Array.isArray(protocols) ? protocols.join(', ') : (protocols || ''), new URL(PAGE_URL).origin);
      }
      send(d) {
        if (this.readyState !== 1) { if (this.readyState === 0) throw new G.DOMException('Still in CONNECTING state', 'InvalidStateError'); return; }
        if (typeof d === 'string') { N.wsSend(this._id, d, false); return; }
        let u8 = null;
        if (d instanceof ArrayBuffer) u8 = new Uint8Array(d); else if (ArrayBuffer.isView(d)) u8 = new Uint8Array(d.buffer, d.byteOffset, d.byteLength);
        if (u8) { let s = ''; for (let i = 0; i < u8.length; i++) s += String.fromCharCode(u8[i]); N.wsSend(this._id, s, true); }
        else if (d && d._s !== undefined) N.wsSend(this._id, d._s, false); else N.wsSend(this._id, String(d), false);
      }
      close(code, reason) { if (this.readyState >= 2) return; this.readyState = 2; N.wsClose(this._id, code || 1000); }
      addEventListener(t, f) { (this._l[t] = this._l[t] || []).push(f); }
      removeEventListener(t, f) { if (this._l[t]) this._l[t] = this._l[t].filter((x) => x !== f); }
      dispatchEvent(e) { this._emit(e.type, e); return true; }
      _emit(t, e) { e.target = e.currentTarget = this; const h = this['on' + t]; if (typeof h === 'function') try { h.call(this, e); } catch (x) { log('ws on' + t, x); }
        for (const f of (this._l[t] || []).slice()) try { f.call(this, e); } catch (x) { log('ws ' + t, x); } }
    }
    WebSocket.CONNECTING = 0; WebSocket.OPEN = 1; WebSocket.CLOSING = 2; WebSocket.CLOSED = 3;
    G.WebSocket = WebSocket;
    G.Notification = class Notification { static requestPermission() { return Promise.resolve('denied'); } static get permission() { return 'denied'; } };
    G.trustedTypes = { createPolicy: (n, r) => ({ createHTML: (s) => (r && r.createHTML ? r.createHTML(s) : s), createScript: (s) => (r && r.createScript ? r.createScript(s) : s), createScriptURL: (s) => (r && r.createScriptURL ? r.createScriptURL(s) : s) }), isHTML: () => false, emptyHTML: '' };
    // the window's own events (load, message, popstate, resize...) on an EventTarget
    const winTarget = new G.EventTarget();
    G.addEventListener = (t, f, o) => winTarget.addEventListener(t, f, o);
    G.removeEventListener = (t, f, o) => winTarget.removeEventListener(t, f, o);
    G.dispatchEvent = (e) => winTarget.dispatchEvent(e);
    // b52: Window.prototype's own event methods (polyfills capture them as the "native" ones): always the window's target
    if (G.Window && G.Window.prototype) for (const m of ['addEventListener', 'removeEventListener', 'dispatchEvent'])
      try { Object.defineProperty(G.Window.prototype, m, { value: function (...a) { return winTarget[m](...a); }, writable: true, configurable: true }); } catch (e) {}
    // on<event> handler properties where linkedom has none (document, window, a few element events): frameworks probe
    // "'oninput' in document" to choose the modern event path (React fell back to IE's attachEvent without it)
    const EVN = ['input', 'change', 'click', 'dblclick', 'submit', 'reset', 'focus', 'blur', 'focusin', 'focusout', 'keydown', 'keyup', 'keypress', 'mousedown', 'mouseup', 'mousemove',
      'mouseover', 'mouseout', 'mouseenter', 'mouseleave', 'pointerdown', 'pointerup', 'pointermove', 'pointerover', 'pointerout', 'pointerenter', 'pointerleave', 'pointercancel',
      'touchstart', 'touchend', 'touchmove', 'touchcancel', 'wheel', 'scroll', 'load', 'error', 'abort', 'resize', 'select', 'selectionchange', 'beforeinput', 'compositionstart',
      'compositionend', 'contextmenu', 'drag', 'dragstart', 'dragend', 'dragover', 'drop', 'animationend', 'transitionend', 'toggle', 'invalid', 'paste', 'copy', 'cut', 'popstate',
      'hashchange', 'message', 'beforeunload', 'unload', 'pageshow', 'pagehide', 'visibilitychange', 'readystatechange', 'DOMContentLoaded', 'online', 'offline', 'storage'];
    const onProp = (obj, n, tgt) => {
      const k = 'on' + n;
      let has = false;
      try { has = Object.getOwnPropertyDescriptor(obj, k) !== undefined || (k in obj && typeof Object.getPrototypeOf(obj) === 'object' && obj !== G); } catch (e) {}
      if (has) return;
      let cur = null;
      try { Object.defineProperty(obj, k, { get: () => cur, set: (f) => { if (cur) tgt.removeEventListener(n, cur); cur = typeof f === 'function' ? f : null; if (cur) tgt.addEventListener(n, cur); }, configurable: true, enumerable: true }); } catch (e) {}
    };
    for (const n of EVN) { onProp(doc, n, doc); onProp(G, n, { addEventListener: G.addEventListener, removeEventListener: G.removeEventListener }); }
    if (G.HTMLElement) for (const n of EVN) { const k = 'on' + n; if (!(k in G.HTMLElement.prototype)) { try { Object.defineProperty(G.HTMLElement.prototype, k, { get() { return this['__pp' + k] || null; }, set(f) { if (this['__pp' + k]) this.removeEventListener(n, this['__pp' + k]); this['__pp' + k] = typeof f === 'function' ? f : null; if (this['__pp' + k]) this.addEventListener(n, this['__pp' + k]); }, configurable: true }); } catch (e) {} } }
    W = { Event: G.Event, CustomEvent: G.CustomEvent, MouseEvent: G.MouseEvent, KeyboardEvent: G.KeyboardEvent, InputEvent: G.InputEvent, FocusEvent: G.FocusEvent, SubmitEvent: G.SubmitEvent, MessageEvent: G.MessageEvent, PopStateEvent: G.PopStateEvent, dispatchEvent: (e) => winTarget.dispatchEvent(e) };
  }

  // ---------------------------------------------------------------- b51: <input type=file>: folders and files of the console
  const ROOTS = globalThis.__PP_TEST_ROOTS || [['PS Play downloads', '/data/ps_play/downloads'], ['USB 0', '/mnt/usb0'], ['USB 1', '/mnt/usb1'], ['External / M.2', '/mnt/ext0'], ['Console data', '/data']];
  const MIME = { jpg: 'image/jpeg', jpeg: 'image/jpeg', png: 'image/png', gif: 'image/gif', webp: 'image/webp', bmp: 'image/bmp', svg: 'image/svg+xml', pdf: 'application/pdf', txt: 'text/plain',
    json: 'application/json', zip: 'application/zip', mp4: 'video/mp4', mkv: 'video/x-matroska', mp3: 'audio/mpeg', wav: 'audio/wav', html: 'text/html', csv: 'text/csv', xml: 'application/xml', '7z': 'application/x-7z-compressed', rar: 'application/vnd.rar' };
  const mimeOf = (n) => MIME[(n.split('.').pop() || '').toLowerCase()] || 'application/octet-stream';
  function accepts(input, name) {
    const a = (input.getAttribute('accept') || '').toLowerCase().split(',').map((x) => x.trim()).filter(Boolean);
    if (!a.length) return true;
    const ext = '.' + (name.split('.').pop() || '').toLowerCase(), mt = mimeOf(name);
    return a.some((x) => x === ext || x === mt || (x.endsWith('/*') && mt.startsWith(x.slice(0, -1))));
  }
  function openPicker(input, dir) {
    closeSelect();
    const g = box(input) || { x: 40, y: scrollY + 40, w: 300, h: 30 };
    const list = D.createElement('div');
    list.setAttribute('style', 'position:absolute;z-index:99999;left:' + Math.min(g.x, 600) + 'px;top:' + (g.y + g.h + 2) + 'px;width:560px;background:#2b2c2f;border:1px solid #5f6368;border-radius:10px;padding:6px 0;font-family:sans-serif;font-size:16px;color:#e8eaed');
    const row = (label, sub, pick, bold) => { const r = D.createElement('div'); r.setAttribute('style', 'padding:8px 16px' + (bold ? ';font-weight:bold;color:#8ab4f8' : ''));
      r.textContent = label + (sub ? '   ' + sub : ''); r.__pppick = pick; list.appendChild(r); };
    if (!dir) { row('Choose a file - PS5 folders', '', null, true); for (const [n, p] of ROOTS) row('\u25B8 ' + n, p, () => openPicker(input, p)); }
    else {
      row(dir, '', null, true);
      const up = dir.replace(/\/[^\/]+\/?$/, '') || '';
      row('\u25B4 ..', '', () => openPicker(input, up && up !== dir ? up : ''));
      const txt = N.fsList(dir);
      if (txt == null) row('(not readable)', '', null);
      else {
        let shown = 0;
        for (const ln of txt.split('\n')) {
          if (!ln) continue;
          const [name, kind, size] = ln.split('\t');
          if (kind === 'd') row('\u25B8 ' + name, '', () => openPicker(input, dir.replace(/\/$/, '') + '/' + name));
          else if (accepts(input, name)) {
            const sz = +size, s2 = sz > 1048576 ? (sz / 1048576).toFixed(1) + ' MB' : Math.max(1, Math.round(sz / 1024)) + ' KB';
            row(name, s2, () => {
              const path = dir.replace(/\/$/, '') + '/' + name;
              const buf = N.fsRead(path);
              if (!buf) { log('file not readable (or over 64 MB): ' + path); return; }
              const f = new G.File([buf], name, { type: mimeOf(name) });
              input.__ppfiles = input.hasAttribute('multiple') ? (input.__ppfiles || []).concat([f]) : [f];
              internal++; try { input.setAttribute('data-ppfile', name); } finally { internal--; }
              fire(input, 'input'); fire(input, 'change'); markDirty();
            });
            if (++shown > 250) break;
          }
        }
      }
    }
    internal++; try { D.body.appendChild(list); } finally { internal--; }
    selList = list;
    markDirty();
  }

  // ---------------------------------------------------------------- <select>: the list of options, in the page
  let selList = null;
  function closeSelect() { if (selList) { internal++; try { selList.remove(); } finally { internal--; } selList = null; markDirty(); } }
  function openSelect(sel) {
    closeSelect();
    const g = box(sel) || { x: 40, y: scrollY + 40, w: 260, h: 30 };
    const opts = Array.from(sel.querySelectorAll('option'));
    if (!opts.length) return;
    const list = D.createElement('div');
    list.setAttribute('style', 'position:absolute;z-index:99999;left:' + g.x + 'px;top:' + (g.y + g.h + 2) + 'px;min-width:' + Math.max(g.w, 160) + 'px;max-width:640px;' +
      'background:#2b2c2f;border:1px solid #5f6368;border-radius:10px;padding:6px 0;font-family:sans-serif;font-size:17px;color:#e8eaed');
    const cur = sel.selectedIndex;
    opts.forEach((o, i) => {
      const row = D.createElement('div');
      row.setAttribute('style', 'padding:9px 18px;' + (i === cur ? 'background:#3c4043;font-weight:bold' : '') + (o.hasAttribute('disabled') ? ';color:#80868b' : ''));
      row.textContent = o.textContent || o.getAttribute('label') || o.getAttribute('value') || '';
      row.__pppick = () => {
        closeSelect();
        if (o.hasAttribute('disabled')) return;
        sel.selectedIndex = i;
        fire(sel, 'input'); fire(sel, 'change');
        markDirty();
      };
      list.appendChild(row);
    });
    internal++; try { D.body.appendChild(list); } finally { internal--; }
    selList = list;
    markDirty();
  }

  // ---------------------------------------------------------------- the API for the native side
  G.__pp = {
    load(html, url) {
      pageGen++;
      PAGE_URL = url || 'about:blank';
      idSeq = 1; byId.clear(); focused = null; geom = new Map(); scrollY = 0; histStack.length = 0; histStack.push({ url: PAGE_URL, state: null }); histPos = 0;
      for (const p of pending.values()) p.rej && p.rej(new TypeError('navigated'));
      pending.clear(); scriptQueue.length = 0;
      let parsed;
      try { parsed = parseHTML(html || '<html><body></body></html>'); } catch (e) { log('parse', e); parsed = parseHTML('<html><body><pre>Parse error</pre></body></html>'); }
      install(parsed.window, parsed.document);
      D = parsed.document;
      BASE_URL = '';
      { const b = D.querySelector('base[href]'); if (b) { try { BASE_URL = new URL(b.getAttribute('href'), PAGE_URL).href; } catch (e) {} } }
      // document.write / writeln: while a script runs, its HTML goes right after that script (scripts in it run too);
      // later it is appended to the body
      let writing = null;
      D.write = (...a) => { const html = a.join(''); const s = D.currentScript;
        if (s && s.parentNode) { if (!writing || writing.s !== s) writing = { s, buf: '' }; writing.buf += html; }
        else if (D.body) D.body.insertAdjacentHTML('beforeend', html); };
      D.writeln = (...a) => D.write(a.join('') + '\n');
      D.open = () => D; D.close = () => {};
      G.__ppFlushWrite = () => { if (writing && writing.buf) { const { s, buf } = writing; writing = null; try { s.insertAdjacentHTML('afterend', buf); } catch (e) { log('document.write', e); } } };
      try {
        const mo = new G.MutationObserver((list) => {
          for (const m of list) {
            if (m.type === 'attributes' && (m.attributeName === 'data-ppid' || internal)) continue;
            if (m.type === 'attributes' && m.attributeName === 'src' && m.target && m.target.tagName === 'IMG' && G.__ppLoadImg) G.__ppLoadImg(m.target);
            markDirty();
            if (m.type === 'childList') for (const n of m.addedNodes || []) watchInserted(n);
          }
        });
        mo.observe(D, { childList: true, subtree: true, attributes: true, characterData: true });
      } catch (e) { log('MutationObserver', e); }
      for (const m of D.querySelectorAll('video,audio')) mediaify(m);   // b51: before the scripts touch them
      // b51: import maps - sites like GitHub write import "react" and a <script type="importmap"> says what "react" is.
      // Gather them (merging, first wins) and hand the resolver to the native module loader (N.importMap).
      try {
        const map = { imports: {}, scopes: {} };
        for (const im of D.querySelectorAll('script[type="importmap"]')) {
          let j; try { j = JSON.parse(im.textContent || '{}'); } catch (e) { continue; }
          if (j.imports) for (const k in j.imports) if (!(k in map.imports)) map.imports[k] = j.imports[k];
          if (j.scopes) for (const sc in j.scopes) { map.scopes[sc] = Object.assign({}, j.scopes[sc], map.scopes[sc] || {}); }
        }
        if (N.importMap) N.importMap(JSON.stringify(map), PAGE_URL);
      } catch (e) { log('importmap', e); }
      // the page's scripts, in document order (defer / async run after: here the same order, after the parse)
      const list = Array.from(D.querySelectorAll('script'));
      const later = [];
      for (const s of list) { if (s.hasAttribute('defer') || s.hasAttribute('async') || (s.getAttribute('type') || '') === 'module') later.push(s); else { try { runScript(s); } catch (e) { log('script', e); } } }
      D.readyState = 'interactive';
      for (const s of later) { try { runScript(s); } catch (e) { log('script', e); } }
      fire(D, 'readystatechange', { bubbles: false }); fire(D, 'DOMContentLoaded', { bubbles: true, cancelable: false });
      G.setTimeout(() => { D.readyState = 'complete'; fire(D, 'readystatechange', { bubbles: false }); try { winTarget_dispatch('load'); } catch (e) {} fire(W, 'pageshow'); }, 0);
      G.setTimeout(fillLogins, 300);   // b51: after the page built its forms
      markDirty();
      return D.title || '';
    },
    // the document as HTML for litehtml, every element with its data-ppid (the click finds its way back)
    snapshot() {
      // b51: our own serializer - the ids go into the HTML as it is written, the DOM is not touched (writing a
      // data-ppid attribute on every element made linkedom notify its observers each time: seconds on a big page)
      if (!D) return '<html><body></body></html>';
      const VOID = { AREA: 1, BASE: 1, BR: 1, COL: 1, EMBED: 1, HR: 1, IMG: 1, INPUT: 1, LINK: 1, META: 1, PARAM: 1, SOURCE: 1, TRACK: 1, WBR: 1 };
      // b51: the replacements only when there is something to replace (almost never)
      const RE_T = /[&<>]/, RE_A = /[&"<]/;
      const esc = (t) => (RE_T.test(t) ? t.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;') : t);
      const escA = (t) => (RE_A.test(t) ? t.replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;') : t);
      const out = [];
      const fid = focused && focused.__ppid;
      const walk = (n) => {
        const t = n.nodeType;
        if (t === 3) { out.push(esc(n.data || '')); return; }
        if (t !== 1) return;   // comments, processing instructions
        const tag = n.tagName;
        if (tag === 'SCRIPT' || tag === 'TEMPLATE' || tag === 'NOSCRIPT') return;   // nothing litehtml draws
        let id = n.__ppid;
        if (!id) { id = idSeq++; n.__ppid = id; byId.set(id, n); }
        const name = n.localName || tag.toLowerCase();
        let s = '<' + name;
        const attrs = n.attributes;
        const na = attrs.length;
        let hadValue = false;
        const form = tag === 'INPUT' || tag === 'TEXTAREA';
        for (let i = 0; i < na; i++) {
          const at = attrs[i];
          const an = at.name;
          if (an === 'data-ppid') continue;
          if (form && an === 'value') { hadValue = true; continue; }
          const av = at.value;
          s += ' ' + an + '="' + (av == null ? '' : escA(typeof av === 'string' ? av : String(av))) + '"';
        }
        if (tag === 'INPUT' || tag === 'TEXTAREA') { const v = n.value; if (v != null && v !== '') s += ' value="' + escA(String(v)) + '"'; else if (hadValue) s += ' value="' + escA(n.getAttribute('value') || '') + '"'; }
        if (tag === 'INPUT' && (n.type === 'checkbox' || n.type === 'radio') && n.checked && !n.hasAttribute('checked')) s += ' checked';
        s += ' data-ppid="' + id + '"';
        if (id === fid) s += ' data-ppfocus=""';
        out.push(s + '>');
        if (VOID[tag]) return;
        if (tag === 'STYLE') out.push(n.textContent || '');
        else if (tag === 'TEXTAREA') out.push(esc(n.value != null ? String(n.value) : n.textContent || ''));
        else for (let c = n.firstChild; c; c = c.nextSibling) walk(c);
        out.push('</' + name + '>');
      };
      walk(D.documentElement);
      dirty = false;
      const h = out.join('');
      return '<!DOCTYPE html>' + h.replace(/<\/head>/i, '<style>[hidden]{display:none}[data-ppfocus]{outline:2px solid #8ab4f8}</style></head>');
    },
    isDirty: () => dirty,
    title: () => (D ? D.title || '' : ''),
    url: () => PAGE_URL,
    // a click on the element with this id (from litehtml's hit test)
    click(id) { const el = byId.get(id); if (!el || !el.isConnected) return; this._activate(el); },
    _activate(el) {
      if (selList && !(el === selList || selList.contains(el))) closeSelect();
      const opts = { clientX: 0, clientY: 0, button: 0, buttons: 1, view: G };
      fire(el, 'pointerdown', opts, 'PointerEvent'); fire(el, 'mousedown', opts, 'MouseEvent');
      let f = el; while (f && !focusable(f)) f = f.parentElement;
      setFocus(f || null);
      fire(el, 'pointerup', opts, 'PointerEvent'); fire(el, 'mouseup', opts, 'MouseEvent');
      if (!fire(el, 'click', opts, 'MouseEvent')) return;   // the page took it
      // the default action of the nearest element that has one
      for (let e = el; e && e.tagName; e = e.parentElement) {
        const tag = e.tagName;
        if (tag === 'A' && e.hasAttribute('href')) {
          const href = e.getAttribute('href');
          if (/^javascript:/i.test(href)) { try { N.evalScript(decodeURIComponent(href.slice(11)), PAGE_URL); } catch (x) {} return; }
          if (href.startsWith('#')) { G.location.hash = href; return; }
          if (e.hasAttribute('download')) { N.nav(resolve(href), 4, ''); return; }
          const tg = (e.getAttribute('target') || '').toLowerCase();
          N.nav(resolve(href), tg && tg !== '_self' && tg !== '_parent' && tg !== '_top' ? 6 : 0, '');   // b51: target=_blank -> a new tab
          return;
        }
        if (tag === 'LABEL') { const c = e.getAttribute('for') ? D.getElementById(e.getAttribute('for')) : e.querySelector('input,select,textarea'); if (c && c !== el) { this._activate(c); } return; }
        if (tag === 'INPUT') {
          const t = (e.getAttribute('type') || 'text').toLowerCase();
          if (t === 'checkbox') { e.checked = !e.checked; internal++; try { if (e.checked) e.setAttribute('checked', ''); else e.removeAttribute('checked'); } finally { internal--; } markDirty(); fire(e, 'input'); fire(e, 'change'); return; }
          if (t === 'radio') { const n = e.getAttribute('name'); const fm = formOf(e) || D; if (n) for (const r of fm.querySelectorAll('input[type=radio][name="' + n + '"]')) { r.checked = false; r.removeAttribute('checked'); } e.checked = true; e.setAttribute('checked', ''); fire(e, 'input'); fire(e, 'change'); return; }
          if (t === 'submit' || t === 'image') { const fm = formOf(e); if (fm) submitForm(fm, e); return; }
          if (t === 'file') { openPicker(e, ''); return; }   // b51
          if (t === 'reset') return;
          return;   // a text field: focused above, the native side opens the keyboard
        }
        if (tag === 'BUTTON') { const t = (e.getAttribute('type') || 'submit').toLowerCase(); if (t === 'submit') { const fm = formOf(e); if (fm) submitForm(fm, e); } return; }
        if (tag === 'SUMMARY') { const d = e.parentElement; if (d && d.tagName === 'DETAILS') { if (d.hasAttribute('open')) d.removeAttribute('open'); else d.setAttribute('open', ''); } return; }
        if (tag === 'VIDEO' || tag === 'AUDIO') {   // b51: in the page; an HLS playlist (no MSE player on the page) goes to PS Play's player
          const src = e.getAttribute('src') || (e.querySelector('source[src]') ? e.querySelector('source[src]').getAttribute('src') : '');
          if (/\.m3u8(\?|$)/i.test(src || '')) { N.media(resolve(src)); return; }
          if (e.paused) e.play(); else e.pause();
          return;
        }
        if (tag === 'OPTION' && e.__pppick) { e.__pppick(); return; }
        if (tag === 'DIV' && e.__pppick) { const f = e.__pppick; if (!(selList && selList.contains(e) && f && f.length === 0 && false)) closeSelect(); f(); return; }
        if (tag === 'SELECT') { openSelect(e); return; }
      }
    },
    // what the keyboard edits: {editable, value, password, multiline}
    focusInfo() { const e = focused; if (!editable(e)) return '{"editable":false}';
      const v = e.tagName === 'INPUT' || e.tagName === 'TEXTAREA' ? (e.value != null ? String(e.value) : '') : e.textContent;
      return JSON.stringify({ editable: true, value: v, password: (e.getAttribute('type') || '').toLowerCase() === 'password', multiline: e.tagName === 'TEXTAREA', placeholder: e.getAttribute('placeholder') || e.getAttribute('aria-label') || '' }); },
    // the keyboard's text into the focused field; Enter submits
    type(text, submit) {
      const e = focused;
      if (!editable(e)) return;
      if (e.tagName === 'INPUT' || e.tagName === 'TEXTAREA') {
        // the value set from "below", like a user typing: through the prototype's setter, not the instance's (React and
        // others wrap the instance's value to track their own writes - a write through it looks like no change)
        let d = null;
        for (let p = Object.getPrototypeOf(e); p && !d; p = Object.getPrototypeOf(p)) d = Object.getOwnPropertyDescriptor(p, 'value');
        if (d && d.set) d.set.call(e, text); else e.value = text;
        internal++; try { e.setAttribute('value', text); } finally { internal--; }
      }
      else e.textContent = text;
      fire(e, 'keydown', { key: 'Unidentified', code: '' }, 'KeyboardEvent');
      fire(e, 'beforeinput', { data: text, inputType: 'insertText' }, 'InputEvent');
      fire(e, 'input', { data: text, inputType: 'insertText' }, 'InputEvent');
      fire(e, 'keyup', { key: 'Unidentified', code: '' }, 'KeyboardEvent');
      fire(e, 'change');
      markDirty();
      if (submit) this.key('Enter');
    },
    key(k) {
      const e = focused || D.body;
      // b52: 'down:KEY' / 'up:KEY' = a key held (games: WASD, arrows, space) - keydown repeats are the page's business
      if (k && (k.startsWith('down:') || k.startsWith('up:'))) {
        const up = k.startsWith('up:'), key = k.slice(up ? 3 : 5);
        const CODES = { ' ': 'Space', Enter: 'Enter', Escape: 'Escape', Shift: 'ShiftLeft', Tab: 'Tab', ArrowUp: 'ArrowUp', ArrowDown: 'ArrowDown', ArrowLeft: 'ArrowLeft', ArrowRight: 'ArrowRight' };
        const KC = { ' ': 32, Enter: 13, Escape: 27, Shift: 16, Tab: 9, ArrowUp: 38, ArrowDown: 40, ArrowLeft: 37, ArrowRight: 39 };
        const code = CODES[key] || (key.length === 1 ? (/[a-z]/i.test(key) ? 'Key' + key.toUpperCase() : 'Digit' + key) : key);
        const kc = KC[key] || (key.length === 1 ? key.toUpperCase().charCodeAt(0) : 0);
        const init = { key, code, keyCode: kc, which: kc, shiftKey: key === 'Shift', repeat: false };
        fire(e, up ? 'keyup' : 'keydown', init, 'KeyboardEvent');
        return;
      }
      const kc = { Enter: 13, Escape: 27, Backspace: 8, Tab: 9, ArrowUp: 38, ArrowDown: 40, ArrowLeft: 37, ArrowRight: 39, ' ': 32 }[k] || (k && k.length === 1 ? k.toUpperCase().charCodeAt(0) : 0);
      const init = { key: k, code: k === 'Enter' ? 'Enter' : k, keyCode: kc, which: kc, charCode: k.length === 1 ? kc : 0 };
      const go = fire(e, 'keydown', init, 'KeyboardEvent');
      if (k === 'Enter') fire(e, 'keypress', init, 'KeyboardEvent');
      fire(e, 'keyup', init, 'KeyboardEvent');
      if (go && k === 'Enter' && e && e.tagName === 'INPUT') { const fm = formOf(e); if (fm) { const sb = fm.querySelector('[type=submit],button:not([type]),button[type=submit]'); submitForm(fm, sb); } }
      else if (k === 'Enter' && e && e.tagName === 'INPUT') { const fm = formOf(e); if (fm) saveLogin(fm); }
    },
    // back / forward inside the page (pushState); false = the native side goes to the previous page
    back() { if (histPos > 0) { histPos--; PAGE_URL = histStack[histPos].url; N.urlChanged(PAGE_URL); fire(W, 'popstate', { state: histStack[histPos].state }, 'PopStateEvent'); return true; } return false; },
    forward() { if (histPos + 1 < histStack.length) { histPos++; PAGE_URL = histStack[histPos].url; N.urlChanged(PAGE_URL); fire(W, 'popstate', { state: histStack[histPos].state }, 'PopStateEvent'); return true; } return false; },
    // the native side: a request finished
    deliver(id, status, body, headers, finalUrl) { const p = pending.get(id); if (!p) return; pending.delete(id); if (p.gen !== pageGen) return; p.res({ status, body, headers, url: finalUrl }); },
    // after each layout: "id:x,y,w,h;..." and the page height; observers re-check, sizes are real from now on
    setGeom(str, page) {
      const m = new Map();
      for (const part of String(str).split(';')) { if (!part) continue; const c = part.indexOf(':'); const v = part.slice(c + 1).split(','); m.set(+part.slice(0, c), { x: +v[0], y: +v[1], w: +v[2], h: +v[3] }); }
      geom = m; pageH = page || pageH;
      for (const io of ioList) io._check();
    },
    // the user scrolled (or a script did): scroll events, observers
    setScroll(y, vw, vh) {
      const moved = y !== scrollY;
      scrollY = y; if (vw) viewW = vw; if (vh) viewH = vh;
      if (moved) { fire(D, 'scroll', { bubbles: false, cancelable: false }); try { winTarget_dispatch('scroll'); } catch (e) {} }
      for (const io of ioList) io._check();
    },
    // b51: a WebSocket event from the native side
    wsEvent(id, kind, data, code) {
      const w = wsMap.get(id); if (!w) return;
      if (kind === 1) { w.readyState = 1; w._emit('open', { type: 'open' }); }
      else if (kind === 2) w._emit('message', { type: 'message', data, origin: new URL(w.url.replace(/^ws/, 'http')).origin });
      else if (kind === 3) w._emit('message', { type: 'message', data: w.binaryType === 'arraybuffer' ? data : new G.Blob([String.fromCharCode.apply(null, new Uint8Array(data))]), origin: '' });
      else if (kind === 5) w._emit('error', { type: 'error' });
      else if (kind === 4) { w.readyState = 3; wsMap.delete(id); w._emit('close', { type: 'close', code: code || 1006, reason: '', wasClean: code === 1000 }); }
    },
    hrefOf(id) { for (let e = byId.get(id); e && e.tagName; e = e.parentElement) if (e.tagName === 'A' && e.hasAttribute('href')) return resolve(e.getAttribute('href')); return ''; },
  };
  function winTarget_dispatch(type) { const e = mkEvent(type, { bubbles: false, cancelable: false }); W.dispatchEvent(e); if (typeof G['on' + type] === 'function') try { G['on' + type](e); } catch (x) { log('on' + type, x); } }
})();
