/* PS Play web panel service worker (v8.96). Nothing is cached: every page comes from the console, so the panel is never
 * stale after an update. It lets phones install the panel as a real app (over HTTPS) and removes the v8.46 shell cache. */
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => {
  e.waitUntil(caches.keys().then(keys => Promise.all(keys.map(k => caches.delete(k)))).then(() => self.clients.claim()));
});
self.addEventListener('fetch', e => {
  if (e.request.mode !== 'navigate') return; // data, streams and downloads go straight to the console
  e.respondWith(fetch(e.request).catch(() => new Response(
    '<!doctype html><meta name=viewport content="width=device-width,initial-scale=1"><body style="margin:0;display:grid;' +
    'place-items:center;min-height:100vh;background:#0b0e14;color:#e8ecf4;font:16px system-ui;text-align:center">' +
    '<div><h2>PS Play</h2><p>The console is not reachable.<br>Check that it is on and on the same network.</p></div>',
    {headers: {'Content-Type': 'text/html; charset=utf-8'}})));
});
