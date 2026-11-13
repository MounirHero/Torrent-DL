/* PS Play Web App service worker (v8.46). App shell cached for instant, offline-capable start;
 * everything under /api is always fetched live (never cached). */
const SHELL = 'psplay-shell-v8_46';
const ASSETS = ['/', '/style.css', '/app.js', '/manifest.webmanifest', '/icon-192.png', '/icon-512.png'];
self.addEventListener('install', e => {
  self.skipWaiting();
  e.waitUntil(caches.open(SHELL).then(c => c.addAll(ASSETS).catch(() => {})));
});
self.addEventListener('activate', e => {
  e.waitUntil(caches.keys().then(keys =>
    Promise.all(keys.filter(k => k !== SHELL).map(k => caches.delete(k)))).then(() => self.clients.claim()));
});
self.addEventListener('fetch', e => {
  const url = new URL(e.request.url);
  if (e.request.method !== 'GET') return;                 // POST/actions: straight to the console
  if (url.pathname.startsWith('/api') || url.pathname.startsWith('/upload') ||
      url.pathname.startsWith('/dlna') || url.pathname.startsWith('/stream')) return; // live data
  // app shell: cache first, fall back to the network, then refresh the cache copy
  e.respondWith(caches.match(e.request).then(hit => {
    const net = fetch(e.request).then(r => {
      if (r && r.status === 200 && (url.pathname === '/' || ASSETS.includes(url.pathname)))
        caches.open(SHELL).then(c => c.put(e.request, r.clone()));
      return r;
    }).catch(() => hit);
    return hit || net;
  }));
});
