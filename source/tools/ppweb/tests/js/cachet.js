const store = {}; __N.storeGet = (o) => store[o] || '{}'; __N.storeSet = (o, j) => { store[o] = j; };
__N.digest = () => new ArrayBuffer(32);
__pp.load('<html><body><p id="o"></p><script>(async () => { const out = [];' +
 'const reg = await navigator.serviceWorker.register("/sw.js"); await navigator.serviceWorker.ready; out.push("sw " + reg.active.state + " scope " + new URL(reg.scope).pathname);' +
 'const c = await caches.open("v1"); await c.put("/a.json", new Response(JSON.stringify({ hi: "città" }), { headers: { "content-type": "application/json" } }));' +
 'await c.add("/b.txt"); const r = await caches.match("/a.json"); out.push("match json " + (await r.json()).hi);' +
 'const k = await c.keys(); out.push("keys " + k.map(x => new URL(x.url).pathname).join(","));' +
 'out.push("has v1 " + await caches.has("v1") + ", delete b " + await c.delete("/b.txt"));' +
 'document.getElementById("o").textContent = out.join(" | "); })().catch(e => document.getElementById("o").textContent = "ERR " + e);</script></body></html>', 'https://app.test/');
os.setTimeout(() => {
  PR(document.getElementById('o').textContent);
  __pp.load('<html><body><p id="o"></p><script>caches.open("v1").then(c => c.match("/a.json")).then(r => r ? r.text() : "none").then(t => document.getElementById("o").textContent = "after reload: " + t)</script></body></html>', 'https://app.test/');
  os.setTimeout(() => PR(document.getElementById('o').textContent), 60);
}, 120);
