// ppweb: IndexedDB in JS (b51) - databases, versions + onupgradeneeded, object stores (keyPath, autoIncrement),
// indexes (unique, multiEntry), transactions (auto-commit at the end of the task), requests with onsuccess / onerror and
// events, get / getAll / getAllKeys / getKey / count / put / add / delete / clear, cursors (openCursor, openKeyCursor,
// continue, advance, update, delete, direction), IDBKeyRange. Values are kept as JSON per origin by the native side
// (N.storeGet / storeSet with "idb:" + origin), written after each transaction.
(function () {
  const G = globalThis;
  const cmp = (a, b) => {
    const t = (v) => (Array.isArray(v) ? 4 : typeof v === 'string' ? 3 : v instanceof Date ? 2 : typeof v === 'number' ? 1 : 0);
    const ta = t(a), tb = t(b);
    if (ta !== tb) return ta - tb;
    if (ta === 4) { for (let i = 0; i < Math.min(a.length, b.length); i++) { const c = cmp(a[i], b[i]); if (c) return c; } return a.length - b.length; }
    const x = ta === 2 ? +a : a, y = tb === 2 ? +b : b;
    return x < y ? -1 : x > y ? 1 : 0;
  };
  class IDBKeyRange {
    constructor(lower, upper, lo, uo) { this.lower = lower; this.upper = upper; this.lowerOpen = !!lo; this.upperOpen = !!uo; }
    includes(k) { if (this.lower !== undefined) { const c = cmp(k, this.lower); if (c < 0 || (c === 0 && this.lowerOpen)) return false; }
      if (this.upper !== undefined) { const c = cmp(k, this.upper); if (c > 0 || (c === 0 && this.upperOpen)) return false; } return true; }
    static only(v) { return new IDBKeyRange(v, v, false, false); }
    static lowerBound(v, o) { return new IDBKeyRange(v, undefined, o, false); }
    static upperBound(v, o) { return new IDBKeyRange(undefined, v, false, o); }
    static bound(a, b, lo, uo) { return new IDBKeyRange(a, b, lo, uo); }
  }
  const inRange = (k, q) => q === undefined || q === null ? true : q instanceof IDBKeyRange ? q.includes(k) : cmp(k, q) === 0;
  const keyOf = (v, kp) => { if (kp == null) return undefined; if (Array.isArray(kp)) return kp.map((p) => keyOf(v, p));
    let o = v; for (const part of String(kp).split('.')) { if (o == null) return undefined; o = o[part]; } return o; };
  const setKey = (v, kp, k) => { const parts = String(kp).split('.'); let o = v; for (let i = 0; i < parts.length - 1; i++) { o[parts[i]] = o[parts[i]] || {}; o = o[parts[i]]; } o[parts[parts.length - 1]] = k; };
  const clone = (v) => (v === undefined ? undefined : JSON.parse(JSON.stringify(v, (k, x) => (x instanceof Date ? { __d: +x } : x)), (k, x) => (x && x.__d !== undefined && Object.keys(x).length === 1 ? new Date(x.__d) : x)));
  const domList = (arr) => { const a = arr.slice(); a.contains = (x) => a.includes(x); a.item = (i) => (i < a.length ? a[i] : null); return a; };
  const domErr = (name, msg) => { const e = new Error(msg || name); e.name = name; return e; };
  class Ev { constructor(type, target, extra) { this.type = type; this.target = target; this.currentTarget = target; this.defaultPrevented = false; Object.assign(this, extra || {}); } preventDefault() { this.defaultPrevented = true; } stopPropagation() {} }
  class Target {
    constructor() { this._l = {}; }
    addEventListener(t, f) { (this._l[t] = this._l[t] || []).push(f); }
    removeEventListener(t, f) { if (this._l[t]) this._l[t] = this._l[t].filter((x) => x !== f); }
    _fire(t, extra) { const e = new Ev(t, this, extra); const h = this['on' + t]; if (typeof h === 'function') try { h.call(this, e); } catch (x) { console.log('idb on' + t, x); }
      for (const f of (this._l[t] || []).slice()) try { f.call(this, e); } catch (x) { console.log('idb ' + t, x); } return e; }
  }
  class IDBRequest extends Target { constructor(src, tx) { super(); this.source = src; this.transaction = tx; this.readyState = 'pending'; this.result = undefined; this.error = null; this.onsuccess = this.onerror = null; } }
  class IDBOpenDBRequest extends IDBRequest { constructor() { super(null, null); this.onupgradeneeded = this.onblocked = null; } }

  function makeFactory(N, origin) {
    const KEY = 'idb:' + origin;
    let all = {};   // { dbName: { version, stores: { name: { keyPath, autoInc, seq, recs: [[k, v]], idx: { name: { keyPath, unique, multi } } } } } }
    try { all = JSON.parse(N.storeGet(KEY) || '{}') || {}; } catch (e) { all = {}; }
    let saveQueued = false;
    const save = () => { if (saveQueued) return; saveQueued = true; G.setTimeout(() => { saveQueued = false; try { N.storeSet(KEY, JSON.stringify(all)); } catch (e) {} }, 0); };
    const find = (st, k) => { let lo = 0, hi = st.recs.length - 1; while (lo <= hi) { const m = (lo + hi) >> 1, c = cmp(st.recs[m][0], k); if (c === 0) return m; if (c < 0) lo = m + 1; else hi = m - 1; } return -(lo + 1); };

    class IDBTransaction extends Target {
      constructor(db, names, mode) { super(); this.db = db; this.objectStoreNames = domList(names); this.mode = mode || 'readonly'; this.error = null; this._done = false; this.oncomplete = this.onerror = this.onabort = null; this._pending = 0;
        G.setTimeout(() => this._finish(), 0); }
      objectStore(n) { if (!this.db._d.stores[n]) throw domErr('NotFoundError', 'No objectStore named ' + n); return new IDBObjectStore(this, n); }
      abort() { this._aborted = true; this._fire('abort'); }
      commit() {}
      _req(src, fn) {
        const r = new IDBRequest(src, this);
        this._pending++;
        G.setTimeout(() => {
          try { r.result = fn(); r.readyState = 'done'; r._fire('success'); }
          catch (e) { r.error = e; r.readyState = 'done'; const ev = r._fire('error', { error: e }); if (!ev.defaultPrevented) { this.error = e; } }
          this._pending--;
          if (this._pending === 0) G.setTimeout(() => this._finish(), 0);
        }, 0);
        return r;
      }
      _finish() { if (this._done || this._pending > 0) return; this._done = true; if (this.mode !== 'readonly') save(); if (this._aborted) return; this._fire(this.error ? 'error' : 'complete'); }
    }
    class IDBIndex {
      constructor(store, name) { this.objectStore = store; this.name = name; const d = store._s().idx[name]; this.keyPath = d.keyPath; this.unique = !!d.unique; this.multiEntry = !!d.multi; }
      _rows(q, dir) {
        const st = this.objectStore._s(); const rows = [];
        for (const [pk, v] of st.recs) { let ik = keyOf(v, this.keyPath); if (ik === undefined) continue;
          for (const k of this.multiEntry && Array.isArray(ik) ? ik : [ik]) if (inRange(k, q)) rows.push([k, pk, v]); }
        rows.sort((a, b) => cmp(a[0], b[0]) || cmp(a[1], b[1]));
        if (dir && dir.startsWith('prev')) rows.reverse();
        return rows;
      }
      get(q) { return this.objectStore._tx._req(this, () => { const r = this._rows(q)[0]; return r ? clone(r[2]) : undefined; }); }
      getKey(q) { return this.objectStore._tx._req(this, () => { const r = this._rows(q)[0]; return r ? r[1] : undefined; }); }
      getAll(q, n) { return this.objectStore._tx._req(this, () => this._rows(q).slice(0, n || undefined).map((r) => clone(r[2]))); }
      getAllKeys(q, n) { return this.objectStore._tx._req(this, () => this._rows(q).slice(0, n || undefined).map((r) => r[1])); }
      count(q) { return this.objectStore._tx._req(this, () => this._rows(q).length); }
      openCursor(q, dir) { return this.objectStore._cursor(this._rows(q, dir).map((r) => [r[0], r[1], r[2]]), this, true); }
      openKeyCursor(q, dir) { return this.objectStore._cursor(this._rows(q, dir).map((r) => [r[0], r[1], r[2]]), this, false); }
    }
    class IDBCursor {
      constructor(req, rows, store, withValue) { this._req = req; this._rows = rows; this._i = -1; this._store = store; this._wv = withValue; this.direction = 'next'; this.source = store; }
      _step(n) { this._i += n; const r = this._rows[this._i]; if (!r) { this._req.result = null; return; } this.key = r[0]; this.primaryKey = r[1]; if (this._wv) this.value = clone(r[2]); this._req.result = this; }
      continue(k) { const tx = this._store._tx || this._store.objectStore._tx; tx._pending++;
        G.setTimeout(() => { if (k !== undefined) { do { this._i++; } while (this._rows[this._i] && cmp(this._rows[this._i][0], k) < 0); this._i--; } this._step(1); this._req._fire('success'); tx._pending--; if (tx._pending === 0) G.setTimeout(() => tx._finish(), 0); }, 0); }
      advance(n) { this._i += Math.max(0, n - 1); this.continue(); }
      update(v) { const st = this._store.objectStore || this._store; return st.put(v, st.keyPath == null ? this.primaryKey : undefined); }
      delete() { const st = this._store.objectStore || this._store; return st.delete(this.primaryKey); }
    }
    class IDBObjectStore {
      constructor(tx, name) { this._tx = tx; this.name = name; this.transaction = tx; const s = this._s(); this.keyPath = s.keyPath; this.autoIncrement = !!s.autoInc; this.indexNames = domList(Object.keys(s.idx)); }
      _s() { return this._tx.db._d.stores[this.name]; }
      _ro() { if (this._tx.mode === 'readonly') throw domErr('ReadOnlyError', 'The transaction is read-only'); }
      _write(v, k, add) {
        this._ro(); const st = this._s(); v = clone(v);
        let key = st.keyPath != null ? keyOf(v, st.keyPath) : k;
        if (key === undefined) { if (!st.autoInc) throw domErr('DataError', 'No key'); key = ++st.seq; if (st.keyPath != null) setKey(v, st.keyPath, key); }
        else if (typeof key === 'number' && st.autoInc && key > st.seq) st.seq = Math.floor(key);
        for (const [n, d] of Object.entries(st.idx)) if (d.unique) { const ik = keyOf(v, d.keyPath); if (ik !== undefined && st.recs.some(([pk, r]) => cmp(pk, key) !== 0 && cmp(keyOf(r, d.keyPath), ik) === 0)) throw domErr('ConstraintError', 'Unique index ' + n); }
        const i = find(st, key);
        if (i >= 0) { if (add) throw domErr('ConstraintError', 'Key already exists'); st.recs[i][1] = v; }
        else st.recs.splice(-i - 1, 0, [key, v]);
        return key;
      }
      put(v, k) { return this._tx._req(this, () => this._write(v, k, false)); }
      add(v, k) { return this._tx._req(this, () => this._write(v, k, true)); }
      get(q) { return this._tx._req(this, () => { const st = this._s(); if (q instanceof IDBKeyRange) { const r = st.recs.find(([k]) => q.includes(k)); return r ? clone(r[1]) : undefined; } const i = find(st, q); return i >= 0 ? clone(st.recs[i][1]) : undefined; }); }
      getKey(q) { return this._tx._req(this, () => { const r = this._s().recs.find(([k]) => inRange(k, q)); return r ? r[0] : undefined; }); }
      getAll(q, n) { return this._tx._req(this, () => this._s().recs.filter(([k]) => inRange(k, q)).slice(0, n || undefined).map((r) => clone(r[1]))); }
      getAllKeys(q, n) { return this._tx._req(this, () => this._s().recs.filter(([k]) => inRange(k, q)).slice(0, n || undefined).map((r) => r[0])); }
      count(q) { return this._tx._req(this, () => this._s().recs.filter(([k]) => inRange(k, q)).length); }
      delete(q) { return this._tx._req(this, () => { this._ro(); const st = this._s(); st.recs = st.recs.filter(([k]) => !inRange(k, q)); return undefined; }); }
      clear() { return this._tx._req(this, () => { this._ro(); this._s().recs = []; return undefined; }); }
      index(n) { if (!this._s().idx[n]) throw domErr('NotFoundError', 'No index ' + n); return new IDBIndex(this, n); }
      createIndex(n, kp, o) { this._s().idx[n] = { keyPath: kp, unique: !!(o && o.unique), multi: !!(o && o.multiEntry) }; this.indexNames = domList(Object.keys(this._s().idx)); return new IDBIndex(this, n); }
      deleteIndex(n) { delete this._s().idx[n]; this.indexNames = domList(Object.keys(this._s().idx)); }
      openCursor(q, dir) { let rows = this._s().recs.filter(([k]) => inRange(k, q)).map(([k, v]) => [k, k, v]); if (dir && dir.startsWith('prev')) rows = rows.reverse(); return this._cursor(rows, this, true); }
      openKeyCursor(q, dir) { let rows = this._s().recs.filter(([k]) => inRange(k, q)).map(([k, v]) => [k, k, v]); if (dir && dir.startsWith('prev')) rows = rows.reverse(); return this._cursor(rows, this, false); }
      _cursor(rows, src, wv) { const tx = this._tx; const r = new IDBRequest(src, tx); const c = new IDBCursor(r, rows, src, wv); tx._pending++;
        G.setTimeout(() => { c._step(1); r.readyState = 'done'; r._fire('success'); tx._pending--; if (tx._pending === 0) G.setTimeout(() => tx._finish(), 0); }, 0); return r; }
    }
    class IDBDatabase extends Target {
      constructor(name) { super(); this.name = name; this._d = all[name]; this.version = this._d.version; this.onversionchange = this.onclose = null; this._upgrade = null; }
      get objectStoreNames() { return domList(Object.keys(this._d.stores)); }
      createObjectStore(n, o) { if (this._d.stores[n]) throw domErr('ConstraintError', 'Store exists: ' + n); this._d.stores[n] = { keyPath: o && o.keyPath != null ? o.keyPath : null, autoInc: !!(o && o.autoIncrement), seq: 0, recs: [], idx: {} };
        return new IDBObjectStore(this._upgrade, n); }
      deleteObjectStore(n) { delete this._d.stores[n]; }
      transaction(names, mode) { names = Array.isArray(names) ? names : [names]; for (const n of names) if (!this._d.stores[n]) throw domErr('NotFoundError', 'No objectStore named ' + n); return new IDBTransaction(this, names, mode); }
      close() {}
    }
    return {
      open(name, version) {
        const r = new IDBOpenDBRequest();
        G.setTimeout(() => {
          const old = all[name] ? all[name].version : 0;
          const want = version === undefined ? Math.max(1, old) : version;
          if (want < old) { r.error = domErr('VersionError', 'Lower version'); r._fire('error', { error: r.error }); return; }
          if (!all[name]) all[name] = { version: 0, stores: {} };
          const db = new IDBDatabase(name);
          r.result = db; r.readyState = 'done';
          if (want > old) {
            all[name].version = want; db.version = want;
            const tx = new IDBTransaction(db, Object.keys(all[name].stores), 'versionchange');
            db._upgrade = tx; r.transaction = tx;
            r._fire('upgradeneeded', { oldVersion: old, newVersion: want });
            db._upgrade = null;
            save();
            const done = () => { if (tx._pending > 0) { G.setTimeout(done, 0); return; } r.transaction = null; r._fire('success'); };
            G.setTimeout(done, 0);
          } else r._fire('success');
        }, 0);
        return r;
      },
      deleteDatabase(name) { const r = new IDBOpenDBRequest(); G.setTimeout(() => { delete all[name]; save(); r.readyState = 'done'; r._fire('success', { oldVersion: 0 }); }, 0); return r; },
      databases() { return Promise.resolve(Object.keys(all).map((n) => ({ name: n, version: all[n].version }))); },
      cmp,
    };
  }
  G.__ppMakeIDB = makeFactory;
  G.IDBKeyRange = IDBKeyRange;
})();
