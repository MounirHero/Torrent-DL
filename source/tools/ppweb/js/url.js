// ppweb: URL + URLSearchParams (QuickJS has neither) - the parts pages use: parsing, relative resolution, the fields,
// searchParams kept in sync, toString / href / toJSON.
(function () {
  const G = globalThis;
  if (typeof G.URL === 'function' && typeof G.URLSearchParams === 'function') return;
  const enc = (s) => encodeURIComponent(s).replace(/%20/g, '+');
  const dec = (s) => { try { return decodeURIComponent(String(s).replace(/\+/g, ' ')); } catch (e) { return String(s); } };
  class URLSearchParams {
    constructor(init) {
      this._l = [];
      this._url = null;
      if (init == null) return;
      if (typeof init === 'string') { this._parse(init); return; }
      if (init instanceof URLSearchParams) { this._l = init._l.map((p) => p.slice()); return; }
      if (Array.isArray(init)) { for (const p of init) this._l.push([String(p[0]), String(p[1])]); return; }
      if (typeof init === 'object') { if (typeof init.forEach === 'function' && init.entries) { for (const [k, v] of init.entries()) this._l.push([String(k), String(v)]); return; }
        for (const k of Object.keys(init)) this._l.push([k, String(init[k])]); }
    }
    _parse(s) { this._l = []; s = String(s); if (s[0] === '?') s = s.slice(1);
      for (const part of s.split('&')) { if (!part) continue; const i = part.indexOf('='); this._l.push(i < 0 ? [dec(part), ''] : [dec(part.slice(0, i)), dec(part.slice(i + 1))]); } }
    _upd() { if (this._url) { const q = this.toString(); this._url._search = q ? '?' + q : ''; } }
    append(k, v) { this._l.push([String(k), String(v)]); this._upd(); }
    delete(k) { k = String(k); this._l = this._l.filter((p) => p[0] !== k); this._upd(); }
    get(k) { k = String(k); const p = this._l.find((q) => q[0] === k); return p ? p[1] : null; }
    getAll(k) { k = String(k); return this._l.filter((p) => p[0] === k).map((p) => p[1]); }
    has(k) { k = String(k); return this._l.some((p) => p[0] === k); }
    set(k, v) { k = String(k); const i = this._l.findIndex((p) => p[0] === k); if (i < 0) this._l.push([k, String(v)]); else { this._l[i][1] = String(v); this._l = this._l.filter((p, j) => j <= i || p[0] !== k); } this._upd(); }
    sort() { this._l.sort((a, b) => (a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0)); this._upd(); }
    forEach(f, t) { for (const p of this._l) f.call(t, p[1], p[0], this); }
    keys() { return this._l.map((p) => p[0])[Symbol.iterator](); }
    values() { return this._l.map((p) => p[1])[Symbol.iterator](); }
    entries() { return this._l.map((p) => [p[0], p[1]])[Symbol.iterator](); }
    [Symbol.iterator]() { return this.entries(); }
    get size() { return this._l.length; }
    toString() { return this._l.map((p) => enc(p[0]) + '=' + enc(p[1])).join('&'); }
  }
  const DEF = { 'http:': '80', 'https:': '443', 'ws:': '80', 'wss:': '443', 'ftp:': '21' };
  function removeDots(path) {
    const out = [];
    for (const seg of path.split('/')) { if (seg === '..') { if (out.length > 1) out.pop(); } else if (seg !== '.') out.push(seg); }
    let r = out.join('/'); if (!r.startsWith('/')) r = '/' + r;
    if (/\/\.\.?$/.test(path)) r += r.endsWith('/') ? '' : '/';
    return r;
  }
  class URL {
    constructor(u, base) {
      u = String(u).trim();
      const abs = /^([a-zA-Z][a-zA-Z0-9+.-]*):/.exec(u);
      if (!abs) {
        if (base === undefined) throw new TypeError('Invalid URL: ' + u);
        const b = base instanceof URL ? base : new URL(String(base));
        if (u.startsWith('//')) u = b.protocol + u;
        else if (u.startsWith('/')) u = b.origin + u;
        else if (u.startsWith('?')) u = b.origin + b.pathname + u;
        else if (u.startsWith('#')) u = b.origin + b.pathname + b.search + u;
        else if (u === '') u = b.href.split('#')[0];
        else { const p = b.pathname.slice(0, b.pathname.lastIndexOf('/') + 1); u = b.origin + p + u; }
      }
      this._parse(u);
    }
    _parse(u) {
      const m = /^([a-zA-Z][a-zA-Z0-9+.-]*:)(\/\/([^\/?#]*))?([^?#]*)(\?[^#]*)?(#.*)?$/.exec(u);
      if (!m) throw new TypeError('Invalid URL: ' + u);
      this._protocol = m[1].toLowerCase();
      let auth = m[3] || '';
      this._username = ''; this._password = '';
      const at = auth.lastIndexOf('@');
      if (at >= 0) { const cred = auth.slice(0, at); auth = auth.slice(at + 1); const c = cred.indexOf(':'); this._username = c < 0 ? cred : cred.slice(0, c); this._password = c < 0 ? '' : cred.slice(c + 1); }
      const pm = /^(\[[^\]]*\]|[^:]*)(?::(\d*))?$/.exec(auth) || ['', auth, ''];
      this._hostname = (pm[1] || '').toLowerCase();
      this._port = pm[2] && pm[2] !== DEF[this._protocol] ? pm[2] : '';
      const special = m[2] !== undefined;
      this._pathname = special ? removeDots(m[4] || '/') : (m[4] || '');
      this._search = m[5] && m[5] !== '?' ? m[5] : '';
      this._hash = m[6] && m[6] !== '#' ? m[6] : '';
      this._special = special;
      this._sp = null;
    }
    get protocol() { return this._protocol; } set protocol(v) { v = String(v); this._protocol = (v.endsWith(':') ? v : v + ':').toLowerCase(); }
    get username() { return this._username; } set username(v) { this._username = String(v); }
    get password() { return this._password; } set password(v) { this._password = String(v); }
    get hostname() { return this._hostname; } set hostname(v) { this._hostname = String(v).toLowerCase(); }
    get port() { return this._port; } set port(v) { v = String(v); this._port = v === DEF[this._protocol] ? '' : v; }
    get host() { return this._hostname + (this._port ? ':' + this._port : ''); }
    set host(v) { const i = String(v).indexOf(':'); if (i < 0) { this._hostname = String(v).toLowerCase(); this._port = ''; } else { this._hostname = String(v).slice(0, i).toLowerCase(); this.port = String(v).slice(i + 1); } }
    get origin() { return this._special ? this._protocol + '//' + this.host : 'null'; }
    get pathname() { return this._pathname; } set pathname(v) { v = String(v); this._pathname = this._special ? removeDots(v.startsWith('/') ? v : '/' + v) : v; }
    get search() { return this._search; }
    set search(v) { v = String(v); this._search = v && v !== '?' ? (v[0] === '?' ? v : '?' + v) : ''; if (this._sp) this._sp._parse(this._search); }
    get searchParams() { if (!this._sp) { this._sp = new URLSearchParams(this._search); this._sp._url = this; } return this._sp; }
    get hash() { return this._hash; } set hash(v) { v = String(v); this._hash = v && v !== '#' ? (v[0] === '#' ? v : '#' + v) : ''; }
    get href() { const cred = this._username ? this._username + (this._password ? ':' + this._password : '') + '@' : '';
      return this._protocol + (this._special ? '//' + cred + this.host : '') + this._pathname + this._search + this._hash; }
    set href(v) { this._parse(String(v)); }
    toString() { return this.href; }
    toJSON() { return this.href; }
    static canParse(u, b) { try { new URL(u, b); return true; } catch (e) { return false; } }
    static createObjectURL() { return 'blob:ppweb/' + Math.random().toString(36).slice(2); }
    static revokeObjectURL() {}
  }
  G.URL = URL;
  G.URLSearchParams = URLSearchParams;
})();
