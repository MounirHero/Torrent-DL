// ppweb: Cache API + navigator.serviceWorker (b51). The caches are real (per origin, on disk through the native
// store: "caches:" + origin); a service worker registers and becomes "active" but its script does not intercept
// requests (on the console a worker would only serve offline copies). Push / notifications stay denied.
(function () {
  const G = globalThis;
  G.__ppMakeCaches = (N, origin, mkResponse, resolveUrl, doFetch) => {
    const KEY = 'caches:' + origin;
    let all = {};   // { cacheName: { url: { status, statusText, headers: [[k, v]], body (binary string), type } } }
    try { all = JSON.parse(N.storeGet(KEY) || '{}') || {}; } catch (e) { all = {}; }
    let queued = false;
    const save = () => { if (queued) return; queued = true; G.setTimeout(() => { queued = false; try { const t = JSON.stringify(all); if (t.length < (24 << 20)) N.storeSet(KEY, t); } catch (e) {} }, 0); };
    const keyOf = (req) => { const u = typeof req === 'string' ? req : req && req.url ? req.url : String(req); try { return new URL(u, resolveUrl('.')).href.split('#')[0]; } catch (e) { return u; } };
    const toEntry = (resp) => resp.arrayBuffer().then((ab) => { const u = new Uint8Array(ab); let s = ''; for (let i = 0; i < u.length; i += 8192) s += String.fromCharCode.apply(null, u.subarray(i, i + 8192));
      const h = []; if (resp.headers && resp.headers.forEach) resp.headers.forEach((v, k) => h.push([k, v])); return { status: resp.status, statusText: resp.statusText || '', headers: h, body: s, url: resp.url || '' }; });
    const fromEntry = (e) => { const u = new Uint8Array(e.body.length); for (let i = 0; i < u.length; i++) u[i] = e.body.charCodeAt(i) & 255; const r = mkResponse(u.buffer, { status: e.status, statusText: e.statusText, headers: e.headers, url: e.url }); return r; };
    const matchIn = (c, req, opt) => { const k = keyOf(req); if (c[k]) return c[k]; if (opt && opt.ignoreSearch) { const b = k.split('?')[0]; for (const x of Object.keys(c)) if (x.split('?')[0] === b) return c[x]; } return null; };
    class Cache {
      constructor(name) { this._n = name; }
      _c() { return all[this._n] || (all[this._n] = {}); }
      match(req, opt) { const e = matchIn(this._c(), req, opt); return Promise.resolve(e ? fromEntry(e) : undefined); }
      matchAll(req, opt) { const c = this._c(); const list = req === undefined ? Object.values(c) : [matchIn(c, req, opt)].filter(Boolean); return Promise.resolve(list.map(fromEntry)); }
      put(req, resp) { return toEntry(resp).then((e) => { this._c()[keyOf(req)] = e; save(); }); }
      add(req) { return doFetch(req).then((r) => { if (!r.ok) throw new TypeError('Request failed'); return this.put(req, r); }); }
      addAll(list) { return Promise.all(Array.from(list).map((r) => this.add(r))).then(() => undefined); }
      delete(req, opt) { const c = this._c(); const e = matchIn(c, req, opt); if (!e) return Promise.resolve(false); for (const k of Object.keys(c)) if (c[k] === e) delete c[k]; save(); return Promise.resolve(true); }
      keys() { return Promise.resolve(Object.keys(this._c()).map((u) => ({ url: u, method: 'GET', headers: new G.Headers() }))); }
    }
    return {
      open: (name) => Promise.resolve(new Cache(String(name))),
      has: (name) => Promise.resolve(Object.prototype.hasOwnProperty.call(all, String(name))),
      delete: (name) => { const had = Object.prototype.hasOwnProperty.call(all, String(name)); delete all[String(name)]; save(); return Promise.resolve(had); },
      keys: () => Promise.resolve(Object.keys(all)),
      match: (req, opt) => { for (const n of Object.keys(all)) { const e = matchIn(all[n], req, opt); if (e) return Promise.resolve(fromEntry(e)); } return Promise.resolve(undefined); },
    };
  };
  G.__ppMakeServiceWorker = (resolveUrl) => {
    const regs = new Map();
    const listeners = {};
    const sw = (url) => ({ scriptURL: url, state: 'activated', postMessage() {}, addEventListener() {}, removeEventListener() {}, onstatechange: null, onerror: null });
    const mkReg = (url, scope) => { const w = sw(url); return { scope, installing: null, waiting: null, active: w, navigationPreload: { enable: () => Promise.resolve(), disable: () => Promise.resolve(), setHeaderValue: () => Promise.resolve(), getState: () => Promise.resolve({ enabled: false }) },
      update: () => Promise.resolve(), unregister: () => { regs.delete(scope); return Promise.resolve(true); }, addEventListener() {}, removeEventListener() {}, onupdatefound: null,
      pushManager: { subscribe: () => Promise.reject(new Error('Push is not available')), getSubscription: () => Promise.resolve(null), permissionState: () => Promise.resolve('denied') },
      showNotification: () => Promise.resolve(), getNotifications: () => Promise.resolve([]), sync: { register: () => Promise.resolve(), getTags: () => Promise.resolve([]) } }; };
    let readyRes; const ready = new Promise((r) => { readyRes = r; });
    return {
      controller: null,
      ready,
      register(url, opt) { const u = resolveUrl(url); const scope = resolveUrl((opt && opt.scope) || './'); const r = regs.get(scope) || mkReg(u, scope); regs.set(scope, r); G.setTimeout(() => readyRes(r), 0); return Promise.resolve(r); },
      getRegistration(scope) { return Promise.resolve(regs.get(resolveUrl(scope || './')) || Array.from(regs.values())[0]); },
      getRegistrations() { return Promise.resolve(Array.from(regs.values())); },
      startMessages() {},
      addEventListener(t, f) { (listeners[t] = listeners[t] || []).push(f); }, removeEventListener() {},
      oncontrollerchange: null, onmessage: null, onmessageerror: null,
    };
  };
})();
