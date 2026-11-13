const PR = globalThis.print;
import * as os from 'qjs:os';
import * as std from 'qjs:std';
globalThis.setTimeout = (f, ms, ...a) => os.setTimeout(() => f(...a), ms || 0);
globalThis.clearTimeout = (t) => { try { os.clearTimeout(t); } catch (e) {} };
globalThis.setInterval = (f, ms) => { let h; const tick = () => { f(); h = os.setTimeout(tick, ms || 10); }; h = os.setTimeout(tick, ms || 10); return { stop: () => os.clearTimeout(h) }; };
globalThis.clearInterval = (t) => { if (t && t.stop) t.stop(); };
const navs = [];
globalThis.__N = {
  nav: (u, how, body) => { navs.push([u, how, body]); PR('NAV', how, u, body || ''); },
  req: (id, m, u, b, h) => os.setTimeout(() => __pp.deliver(id, 200, JSON.stringify({ ok: 1, url: u, method: m, body: b, items: ['Apple','Banana','Cherry','Grape','Melon'] }), 'content-type: application/json\r\n', u), 5),
  load: (u) => (u.endsWith('lib.js') ? 'window.LIB_LOADED = true; document.title = "lib ran";' : null),
  evalScript: (code, url) => { try { (0, eval)(code); return true; } catch (e) { PR('SCRIPT ERROR', url, e, e.stack); return false; } },
  evalModule: (code, url) => { try { (0, eval)(code); return true; } catch (e) { PR('MODULE ERROR', e); return false; } },
  cookieGet: () => 'a=1', cookieSet: (s) => PR('COOKIE', s), storeGet: () => '{"k":"v"}', storeSet: (o, j) => PR('STORE', o, j),
  urlChanged: (u) => PR('URL', u), title: () => {}, log: (s) => PR('LOG', s), dirty: () => {}, now: () => Date.now() % 1e7, media: (u) => PR('MEDIA', u),
};
