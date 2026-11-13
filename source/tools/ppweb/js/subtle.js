// ppweb: crypto.subtle (b51) - SHA-1/256/384/512 digest, HMAC sign / verify, AES-GCM / AES-CBC encrypt / decrypt,
// PBKDF2 deriveBits / deriveKey, importKey / exportKey (raw, jwk for octet keys), generateKey - on OpenSSL natives.
(function () {
  const G = globalThis;
  const N = () => G.__N;
  const u8 = (d) => (d instanceof ArrayBuffer ? new Uint8Array(d) : ArrayBuffer.isView(d) ? new Uint8Array(d.buffer, d.byteOffset, d.byteLength) : new Uint8Array(0));
  const buf = (d) => { const a = u8(d); return a.buffer.slice(a.byteOffset, a.byteOffset + a.byteLength); };
  const algName = (a) => (typeof a === 'string' ? a : a && a.name || '').toUpperCase();
  const hashName = (a) => { const h = a && a.hash; return (typeof h === 'string' ? h : h && h.name || 'SHA-256').toUpperCase(); };
  const err = (m, n) => { const e = new Error(m); e.name = n || 'NotSupportedError'; return e; };
  const b64u = { enc: (b) => G.btoa(String.fromCharCode.apply(null, u8(b))).replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/, ''),
    dec: (s) => { s = String(s).replace(/-/g, '+').replace(/_/g, '/'); while (s.length % 4) s += '='; const t = G.atob(s); const a = new Uint8Array(t.length); for (let i = 0; i < t.length; i++) a[i] = t.charCodeAt(i); return a.buffer; } };
  class CryptoKey { constructor(type, algorithm, extractable, usages, raw) { this.type = type; this.algorithm = algorithm; this.extractable = !!extractable; this.usages = usages || []; Object.defineProperty(this, '_raw', { value: raw }); } }
  const P = (f) => { try { return Promise.resolve(f()); } catch (e) { return Promise.reject(e); } };
  // b51: public-key algorithms (ppweb_pk.cpp): keys hold DER - SPKI (public) / PKCS#8 (private)
  const ASYM = ['RSASSA-PKCS1-V1_5', 'RSA-PSS', 'RSA-OAEP', 'ECDSA', 'ECDH'];
  const isAsym = (n) => ASYM.indexOf(n) >= 0;
  const webName = (n) => ({ 'RSASSA-PKCS1-V1_5': 'RSASSA-PKCS1-v1_5' })[n] || n;
  function asymAlgo(n, alg, der, priv) {
    const d = (N().pk('describe', der, priv) || '|').split('|');
    const a = { name: webName(n) };
    if (n.startsWith('RSA')) { a.modulusLength = +d[1]; a.publicExponent = new Uint8Array([1, 0, 1]); a.hash = { name: hashName(alg) }; }
    else a.namedCurve = (d[0].split(':')[1]) || (alg && alg.namedCurve) || 'P-256';
    return a;
  }
  const pubUsages = (n) => (n === 'RSA-OAEP' ? ['encrypt', 'wrapKey'] : n === 'ECDH' ? [] : ['verify']);
  const privUsages = (n) => (n === 'RSA-OAEP' ? ['decrypt', 'unwrapKey'] : n === 'ECDH' ? ['deriveKey', 'deriveBits'] : ['sign']);
  const keep = (u, wanted) => (wanted || []).filter((x) => u.indexOf(x) >= 0);
  const subtle = {
    digest: (a, data) => P(() => { const r = N().digest(algName(a), buf(data)); if (!r) throw err('Unsupported digest ' + algName(a)); return r; }),
    importKey: (fmt, data, alg, ext, usages) => P(() => {
      const n = algName(alg);
      if (isAsym(n)) {
        let der, priv;
        if (fmt === 'spki') { der = buf(data); priv = false; }
        else if (fmt === 'pkcs8') { der = buf(data); priv = true; }
        else if (fmt === 'jwk') { const r = N().pk('fromjwk', JSON.stringify(data)); if (!r) throw err('Bad JWK', 'DataError'); der = r[0]; priv = r[1]; }
        else if (fmt === 'raw' && n.startsWith('EC')) { der = N().pk('rawto', alg.namedCurve || 'P-256', buf(data)); if (!der) throw err('Bad EC point', 'DataError'); priv = false; }
        else throw err('Key format ' + fmt + ' not supported for ' + n);
        if (!N().pk('describe', der, priv)) throw err('Unreadable key', 'DataError');
        return new CryptoKey(priv ? 'private' : 'public', asymAlgo(n, alg, der, priv), ext, usages, der);
      }
      let raw;
      if (fmt === 'raw') raw = buf(data);
      else if (fmt === 'jwk' && data && data.kty === 'oct') raw = b64u.dec(data.k);
      else throw err('Key format ' + fmt + ' not supported');
      const a = { name: n === 'HMAC' ? 'HMAC' : n };
      if (n === 'HMAC') { a.hash = { name: hashName(alg) }; a.length = raw.byteLength * 8; }
      if (n.startsWith('AES')) a.length = raw.byteLength * 8;
      return new CryptoKey('secret', a, ext, usages, raw);
    }),
    exportKey: (fmt, key) => P(() => { if (!key.extractable) throw err('Key not extractable', 'InvalidAccessError');
      if (key.type !== 'secret') {
        const priv = key.type === 'private';
        if (fmt === 'spki' && !priv) return key._raw.slice(0);
        if (fmt === 'pkcs8' && priv) return key._raw.slice(0);
        if (fmt === 'jwk') { const j = JSON.parse(N().pk('tojwk', key._raw, priv)); j.ext = true; j.key_ops = key.usages; return j; }
        if (fmt === 'raw' && !priv && key.algorithm.namedCurve) return N().pk('rawfrom', key._raw);
        throw err('Key format ' + fmt + ' not supported for this key');
      }
      if (fmt === 'raw') return key._raw.slice(0);
      if (fmt === 'jwk') return { kty: 'oct', k: b64u.enc(key._raw), ext: true, key_ops: key.usages }; throw err('Key format ' + fmt + ' not supported'); }),
    generateKey: (alg, ext, usages) => P(() => { const n = algName(alg);
      if (isAsym(n)) {
        const g = N().pk('gen', n.startsWith('RSA') ? 'RSA' : 'EC', alg.modulusLength || 2048, alg.namedCurve || 'P-256');
        if (!g) throw err('Key generation failed', 'OperationError');
        return { publicKey: new CryptoKey('public', asymAlgo(n, alg, g[0], false), true, keep(pubUsages(n), usages), g[0]),
                 privateKey: new CryptoKey('private', asymAlgo(n, alg, g[1], true), ext, keep(privUsages(n), usages), g[1]) };
      }
      const len = n === 'HMAC' ? (alg.length || 512) : (alg.length || 256); const r = new Uint8Array(len / 8); G.crypto.getRandomValues(r);
      return subtle._key(n, alg, ext, usages, r.buffer); }),
    _key: (n, alg, ext, usages, raw) => new CryptoKey('secret', n === 'HMAC' ? { name: 'HMAC', hash: { name: hashName(alg) }, length: raw.byteLength * 8 } : { name: n, length: raw.byteLength * 8 }, ext, usages, raw),
    sign: (alg, key, data) => P(() => { const n = algName(alg);
      if (n === 'RSASSA-PKCS1-V1_5' || n === 'RSA-PSS' || n === 'ECDSA') {
        const h = n === 'ECDSA' ? hashName(alg) : key.algorithm.hash.name;
        const r = N().pk('sign', n === 'RSASSA-PKCS1-V1_5' ? 'RSASSA-PKCS1-v1_5' : n, h, key._raw, buf(data), alg.saltLength || 32);
        if (!r) throw err('Signing failed', 'OperationError'); return r;
      }
      if (n !== 'HMAC') throw err('sign: ' + n); const r = N().hmac(key.algorithm.hash.name, key._raw, buf(data)); if (!r) throw err('HMAC failed', 'OperationError'); return r; }),
    verify: (alg, key, sig, data) => { const n = algName(alg);
      if (n === 'RSASSA-PKCS1-V1_5' || n === 'RSA-PSS' || n === 'ECDSA') return P(() => {
        const h = n === 'ECDSA' ? hashName(alg) : key.algorithm.hash.name;
        const r = N().pk('verify', n === 'RSASSA-PKCS1-V1_5' ? 'RSASSA-PKCS1-v1_5' : n, h, key._raw, buf(sig), buf(data), alg.saltLength || 32);
        if (r === null) throw err('Verification failed', 'OperationError'); return r; });
      return subtle.sign(alg, key, data).then((r) => { const a = u8(r), b = u8(sig); if (a.length !== b.length) return false; let d = 0; for (let i = 0; i < a.length; i++) d |= a[i] ^ b[i]; return d === 0; }); },
    encrypt: (alg, key, data) => P(() => { const n = algName(alg);
      if (n === 'RSA-OAEP') { const r = N().pk('oaep', true, key.algorithm.hash.name, key._raw, buf(data), alg.label ? buf(alg.label) : new ArrayBuffer(0)); if (!r) throw err('Encryption failed', 'OperationError'); return r; }
      const mode = n === 'AES-GCM' ? 'GCM' : n === 'AES-CBC' ? 'CBC' : null; if (!mode) throw err('encrypt: ' + n);
      const r = N().aes(mode, true, key._raw, buf(alg.iv), buf(data), alg.additionalData ? buf(alg.additionalData) : null, alg.tagLength || 128); if (!r) throw err('Encryption failed', 'OperationError'); return r; }),
    decrypt: (alg, key, data) => P(() => { const n = algName(alg);
      if (n === 'RSA-OAEP') { const r = N().pk('oaep', false, key.algorithm.hash.name, key._raw, buf(data), alg.label ? buf(alg.label) : new ArrayBuffer(0)); if (!r) throw err('Decryption failed', 'OperationError'); return r; }
      const mode = n === 'AES-GCM' ? 'GCM' : n === 'AES-CBC' ? 'CBC' : null; if (!mode) throw err('decrypt: ' + n);
      const r = N().aes(mode, false, key._raw, buf(alg.iv), buf(data), alg.additionalData ? buf(alg.additionalData) : null, alg.tagLength || 128); if (!r) throw err('Decryption failed', 'OperationError'); return r; }),
    deriveBits: (alg, key, bits) => P(() => {
      if (algName(alg) === 'ECDH') { const r = N().pk('ecdh', key._raw, alg.public._raw); if (!r) throw err('ECDH failed', 'OperationError'); return bits ? r.slice(0, bits / 8) : r; }
      if (algName(alg) !== 'PBKDF2') throw err('deriveBits: ' + algName(alg)); const r = N().pbkdf2(hashName(alg), key._raw, buf(alg.salt), alg.iterations, bits); if (!r) throw err('PBKDF2 failed', 'OperationError'); return r; }),
    deriveKey: (alg, key, dk, ext, usages) => subtle.deriveBits(alg, key, algName(alg) === 'ECDH' ? (dk.length || 256) : (dk.length || 256)).then((r) => subtle._key(algName(dk), dk, ext, usages, r)),
    wrapKey: () => Promise.reject(err('wrapKey')), unwrapKey: () => Promise.reject(err('unwrapKey')),
  };
  G.__ppSubtle = subtle;
  G.CryptoKey = CryptoKey;
})();
