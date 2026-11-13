__N.digest = () => new ArrayBuffer(32);   // the host harness has no OpenSSL natives (the engine has)
const store = {};
__N.storeGet = (o) => store[o] || '{}';
__N.storeSet = (o, j) => { store[o] = j; };
const app = std.loadFile('/tmp/reacttest/idbapp.bundle.js');
__N.load = (u) => (u.endsWith('app.js') ? app : null);
__pp.load('<html><body><p id="o"></p><script src="/app.js"></script></body></html>', 'https://idb.test/');
os.setTimeout(() => {
  PR(document.getElementById('o').textContent);
  // a reload: the data are still there
  __pp.load('<html><body><p id="o"></p><script>indexedDB.open("games").onsuccess = (e) => { const r = e.target.result.transaction("games").objectStore("games").count(); r.onsuccess = () => { document.getElementById("o").textContent = "after reload, games: " + r.result; }; };</script></body></html>', 'https://idb.test/');
  os.setTimeout(() => PR(document.getElementById('o').textContent), 100);
}, 400);
