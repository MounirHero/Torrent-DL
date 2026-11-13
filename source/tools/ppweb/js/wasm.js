// ppweb: WebAssembly (b51) on wasm3 (src/ppweb_wasm.cpp through __N.wasm). Module / Instance / instantiate /
// compile / validate / *Streaming, exports (functions, memory with a live buffer, globals), imports (functions:
// importObject[module][name]), i64 as BigInt, CompileError / LinkError / RuntimeError.
(function () {
  const G = globalThis;
  const W = (...a) => G.__N.wasm(...a);
  class CompileError extends Error { constructor(m) { super(m); this.name = 'CompileError'; } }
  class LinkError extends Error { constructor(m) { super(m); this.name = 'LinkError'; } }
  class RuntimeError extends Error { constructor(m) { super(m); this.name = 'RuntimeError'; } }
  const toBuf = (src) => {
    if (src instanceof ArrayBuffer) return src;
    if (ArrayBuffer.isView(src)) return src.buffer.slice(src.byteOffset, src.byteOffset + src.byteLength);
    throw new TypeError('WebAssembly: expected an ArrayBuffer or a typed array');
  };
  class Module {
    constructor(bytes) {
      const r = W('compile', toBuf(bytes));
      if (!r) throw new CompileError(W('error') || 'invalid module');
      this._id = r[0]; this._info = JSON.parse(r[1]);
    }
    static imports(m) { return m._info.imports.map((i) => ({ module: i.module, name: i.name, kind: i.kind })); }
    static exports(m) { return m._info.exports.map((e) => ({ name: e.name, kind: e.kind })); }
    static customSections() { return []; }
  }
  class Memory {   // a standalone memory (imports of memory are not supported by wasm3's linking here)
    constructor(desc) { this._buf = new ArrayBuffer(((desc && desc.initial) || 1) * 65536); }
    get buffer() { return this._inst ? (W('memory', this._inst) || this._buf) : this._buf; }
    grow() { return (this.buffer.byteLength / 65536) | 0; }
  }
  class Table { constructor(d) { this.length = (d && d.initial) || 0; } get() { return null; } set() {} grow() { return this.length; } }
  class Global { constructor(d, v) { this._v = v; this.value = v; } valueOf() { return this.value; } }
  class Instance {
    constructor(module, importObject) {
      if (!(module instanceof Module)) throw new TypeError('WebAssembly.Instance: not a Module');
      const fns = [];
      for (const im of module._info.imports) {
        const mod = importObject && importObject[im.module];
        const v = mod ? mod[im.name] : undefined;
        if (typeof v !== 'function') throw new LinkError('import ' + im.module + '.' + im.name + ' is not a function');
        fns.push(v);
      }
      const id = W('instantiate', module._id, fns, 1024);
      if (id === null || id === undefined) { const e = W('error') || 'instantiation failed'; throw (/import/i.test(e) ? new LinkError(e) : new RuntimeError(e)); }
      this._id = id;
      const ex = {};
      for (const e of module._info.exports) {
        if (e.kind === 'function') {
          const name = e.name;
          const f = (...args) => {
            const r = W('call', id, name, args);
            if (r === null) throw new RuntimeError(W('error') || 'trap');
            return r === undefined ? undefined : r[0];
          };
          Object.defineProperty(f, 'name', { value: name }); Object.defineProperty(f, 'length', { value: (e.args || []).length });
          ex[name] = f;
        } else if (e.kind === 'memory') {
          const m = Object.create(Memory.prototype); m._inst = id; m._buf = null;
          ex[e.name] = m;
        } else if (e.kind === 'global') {
          const gname = e.name; const g = Object.create(Global.prototype);
          Object.defineProperty(g, 'value', { get: () => W('global', id, gname), set() {} });
          ex[e.name] = g;
        } else if (e.kind === 'table') ex[e.name] = new Table({ initial: 0 });
      }
      this.exports = Object.freeze(ex);
    }
  }
  const later = (f) => new Promise((res, rej) => G.setTimeout(() => { try { res(f()); } catch (e) { rej(e); } }, 0));
  const bytesOf = (src) => (src && typeof src.arrayBuffer === 'function' ? src.arrayBuffer() : Promise.resolve(src));
  G.WebAssembly = {
    Module, Instance, Memory, Table, Global, CompileError, LinkError, RuntimeError,
    validate: (b) => { try { new Module(b); return true; } catch (e) { return false; } },
    compile: (b) => later(() => new Module(b)),
    instantiate: (src, imp) => (src instanceof Module ? later(() => new Instance(src, imp)) : later(() => { const m = new Module(src); return { module: m, instance: new Instance(m, imp) }; })),
    compileStreaming: (r) => Promise.resolve(r).then(bytesOf).then((b) => new Module(b)),
    instantiateStreaming: (r, imp) => Promise.resolve(r).then(bytesOf).then((b) => { const m = new Module(b); return { module: m, instance: new Instance(m, imp) }; }),
  };
})();
