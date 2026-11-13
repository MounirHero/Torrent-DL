const sent = [];
__N.wsOpen = (id, url, proto, origin) => { PR('wsOpen', id, url, 'origin', origin); os.setTimeout(() => { __pp.wsEvent(id, 1, '', 0); __pp.wsEvent(id, 2, 'welcome', 0); const b = new Uint8Array([7, 8, 9]).buffer; __pp.wsEvent(id, 3, b, 0); }, 5); };
__N.wsSend = (id, d, bin) => { sent.push([d, bin]); };
__N.wsClose = (id, code) => { os.setTimeout(() => __pp.wsEvent(id, 4, '', code), 5); };
__pp.load('<html><body><p id="o"></p><script>' +
  'const ws = new WebSocket("wss://chat.example/socket"); ws.binaryType = "arraybuffer"; const log = [];' +
  'ws.onopen = () => { log.push("open"); ws.send("hi"); ws.send(new Uint8Array([1,2,255])); };' +
  'ws.addEventListener("message", (e) => { log.push(typeof e.data === "string" ? "text:" + e.data : "bin:" + new Uint8Array(e.data).join(",")); if (log.length === 3) ws.close(1000); });' +
  'ws.onclose = (e) => { log.push("close:" + e.code + ":" + ws.readyState); document.getElementById("o").textContent = log.join(" | "); };' +
  '</script></body></html>', 'https://chat.example/');
os.setTimeout(() => PR('page saw:', document.getElementById('o').textContent, '| sent:', JSON.stringify(sent)), 60);
