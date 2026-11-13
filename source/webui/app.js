/* PS Play web panel v2 - one page app on the app's JSON API. v8.78 phase 1: dashboard, remote, files, downloads + torrent,
   IPTV, cast (send a link, bookmarklet), logs. v8.79 phase 2: library (games, music, videos), settings, shop via /api/v2. v8.80: TV guide, photos. */
'use strict';
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => [...r.querySelectorAll(s)];
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'}[c]));
const enc = encodeURIComponent;
const fmtB = b => { b = +b || 0; if (b < 1024) return b + ' B'; const u = ['KB', 'MB', 'GB', 'TB']; let i = -1; do { b /= 1024; i++; } while (b >= 1024 && i < 3); return b.toFixed(b < 10 ? 1 : 0) + ' ' + u[i]; };
const mmss = s => { s = Math.max(0, Math.floor(+s || 0)); const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, x = s % 60; return (h ? h + ':' + String(m).padStart(2, '0') : m) + ':' + String(x).padStart(2, '0'); };
const icon = (n, cls = '') => `<svg class="${cls}"><use href="#i-${n}"/></svg>`;
// v8.96: the service worker makes the panel installable as an app; browsers allow it only over HTTPS
if ('serviceWorker' in navigator && window.isSecureContext) navigator.serviceWorker.register('/sw.js').catch(() => {});
const need_login = r => { if (r.status === 401) { location.href = '/login'; throw new Error('login'); } return r; }; // v8.94: web panel PIN
const api = p => fetch(p).then(need_login).then(r => { if (!r.ok) throw new Error('HTTP ' + r.status); return r.text(); });
// v1.005 FIX: a global 10s timeout on every panel API call. The grey skeleton boxes ("poster grigio") stayed forever
// whenever a request hung with no response; now every japi() always settles, so sections show data or an error, never
// an endless placeholder. Uses AbortController where available, with a Promise.race fallback.
const japi = p => {
  const ctrl = (typeof AbortController !== 'undefined') ? new AbortController() : null;
  const t = setTimeout(() => { if (ctrl) ctrl.abort(); }, 10000);
  const opts = ctrl ? {signal: ctrl.signal} : {};
  const run = fetch(p, opts).then(need_login).then(r => { if (!r.ok) throw new Error('HTTP ' + r.status); return r.json(); });
  const guard = ctrl ? run : Promise.race([run, new Promise((_, rej) => setTimeout(() => rej(new Error('timeout')), 10000))]);
  return guard.finally(() => clearTimeout(t));
};
const post = (p, data) => fetch(p, {method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'},
  body: typeof data === 'string' ? data : Object.keys(data || {}).map(k => enc(k) + '=' + enc(data[k])).join('&')}).then(need_login).then(r => r.text());
const jpost = (p, d) => post(p, d).then(t => { try { return JSON.parse(t); } catch (e) { return {ok: /ok|true|saved|added/i.test(t || '')}; } });
function toast(msg, kind = '') { const t = document.createElement('div'); t.className = 'toast ' + kind; t.textContent = msg; $('#toasts').appendChild(t); setTimeout(() => t.remove(), 3200); }
function sheet(html) { $('#sheet-box').onclick = null; $('#sheet-box').innerHTML = html; /* v8.97: a new sheet never keeps the old one's click handler */ $('#sheet').hidden = false; }
function sheetClose() { $('#sheet').hidden = true; $('#sheet-box').innerHTML = ''; }
// v1.005: upload files to a section-specific folder (dest). The console saves them with the real name + extension and
// the app reads them from the matching folder. accept is an optional file filter (e.g. '.m3u,.m3u8').
function uploadTo(dest, accept, done) {
  const inp = document.createElement('input');
  inp.type = 'file'; inp.multiple = true; if (accept) inp.accept = accept;
  inp.onchange = () => {
    const fs = Array.prototype.slice.call(inp.files); if (!fs.length) return;
    let i = 0; const tot = fs.length;
    (function nx() {
      if (i >= tot) { toast(tot + ' file(s) uploaded', 'ok'); if (done) done(); return; }
      const f = fs[i], x = new XMLHttpRequest();
      x.open('POST', '/upload/file?dest=' + encodeURIComponent(dest), true);
      x.setRequestHeader('X-Filename', encodeURIComponent(f.name));
      x.setRequestHeader('X-Filename-Encoding', 'percent');
      // v1.005 FIX: clear per-file feedback. A non-2xx status now shows an error toast instead of silently claiming success.
      x.upload && (x.upload.onprogress = e => { if (e.lengthComputable && e.total > 300000) toast(f.name + ' ' + Math.round(e.loaded / e.total * 100) + '%'); });
      x.onload = () => {
        if (x.status >= 200 && x.status < 300) { i++; toast((i) + '/' + tot + ' ' + f.name + ' \u2713', 'ok'); nx(); }
        else { toast('Upload failed (' + x.status + '): ' + f.name, 'err'); i++; nx(); } // v1.005: show the real status
      };
      x.onerror = () => { toast('Error on ' + f.name, 'err'); i++; nx(); };
      x.send(f);
    })();
  };
  inp.click();
}
$('#sheet').addEventListener('click', e => { if (e.target.id === 'sheet' || e.target.closest('[data-close]')) sheetClose(); });
const isMedia = n => /\.(mp4|mkv|avi|mov|m4v|webm|ts|m2ts|mpg|mpeg|wmv|flv|mp3|flac|m4a|aac|ogg|opus|wav|m3u8)$/i.test(n || '');
const isImg = n => /\.(jpe?g|png|gif|webp|bmp)$/i.test(n || '');
const kindOf = u => /^magnet:/i.test(u) ? 'magnet' : /\.torrent(\?|$)/i.test(u) ? 'torrent' : (isMedia(u.split('?')[0]) || /youtu\.?be/.test(u)) ? 'media' : 'file';

/* ---------- live status (accent, now playing) ---------- */
let STATUS = {};
function statusTick() {
  japi('/status').then(s => {
    STATUS = s || {};
    if (s && s.version) { const v = document.getElementById('side-ver'); if (v) v.textContent = 'v' + s.version; } // v1.005: show the exact running build
    if (s && s.accent) document.documentElement.style.setProperty('--acc', /^#|rgb/.test(s.accent) ? s.accent : '#' + s.accent);
    const np = $('#top-np');
    if (s && s.title) { np.hidden = false; np.innerHTML = `<i style="background:${s.playing ? 'var(--ok)' : 'var(--warn)'}"></i>${esc(s.title)}`; }
    else np.hidden = true;
    if (ROUTE.page && ROUTE.page.onStatus) ROUTE.page.onStatus(STATUS);
  }).catch(() => {});
}
japi('/api/sysinfo').then(s => { $('#side-ip').textContent = (s.ip || location.hostname) + ':' + (s.port || 2124); }).catch(() => {});

/* ---------- pages ---------- */
const P = {};
const cmd = (c, extra = '') => api('/cmd?c=' + c + extra).catch(() => toast('The console did not answer', 'err'));
// v10.02: a YouTube link opens in PS Play's own YouTube (its page and player on the console), everything else plays directly
const ytId = u => { const m = String(u).match(/(?:youtube\.com\/(?:watch\?(?:.*&)?v=|shorts\/|live\/|embed\/)|youtu\.be\/|music\.youtube\.com\/watch\?(?:.*&)?v=)([\w-]{11})/); return m ? m[1] : ''; };
const playOnPs5 = u => { const id = ytId(u);
  if (id) return jpost('/api/ms/play', {kind: 'youtube', name: 'YouTube', id: 'yt:v:' + id, title: 'YouTube', folder: 1}).then(() => toast('Opening in YouTube on the PS5', 'ok'));
  return api('/play?u=' + enc(u)).then(() => toast('Playing on the PS5', 'ok')).catch(() => toast('Could not start playback', 'err')); };
function sendLink(u) {
  u = (u || '').trim(); if (!u) return;
  const k = kindOf(u);
  if (k === 'magnet' || k === 'torrent') return post('/magnet', {url: u}).then(() => toast('Torrent added', 'ok'));
  return jpost('/api/downloads', {url: u}).then(() => toast('Download started on the PS5', 'ok'));
}

P.dash = {
  title: 'Dashboard', icon: 'home',
  render(v) {
    v.innerHTML = `<div class="grid">
      <div class="card span2" id="d-np"></div>
      <div class="card"><h2>${icon('link')}Send to PS Play</h2>
        <div class="row"><input class="input" id="d-url" placeholder="Paste a link, magnet or video URL" autocomplete="off"></div>
        <div class="ctrls"><button class="btn acc" id="d-play">${icon('play')}Play on PS5</button><button class="btn" id="d-dl">${icon('down')}Download</button></div></div>
      <div class="card"><h2>${icon('down')}Transfers<span class="sp"></span><a class="btn sm ghost" href="#/downloads">All</a></h2><div id="d-tr" class="list"><div class="skel"></div></div></div>
      <div class="card"><h2>${icon('film')}Recent<span class="sp"></span></h2><div id="d-rec" class="list"><div class="skel"></div></div></div>
      <div class="card"><h2>${icon('gear')}System</h2><div class="kv" id="d-sys"><b>Status</b><span class="dim">loading...</span></div></div>
    </div>`;
    $('#d-play').onclick = () => { const u = $('#d-url').value.trim(); if (u) playOnPs5(u); };
    $('#d-dl').onclick = () => { sendLink($('#d-url').value); $('#d-url').value = ''; };
    this.onStatus(STATUS);
    japi('/api/sysinfo').then(s => { $('#d-sys').innerHTML = `<b>App</b><span>${esc(s.app || 'PS Play')}</span><b>Console</b><span>${esc(s.model || 'PS5')}</span><b>Address</b><span>${esc((s.ip || location.hostname) + ':' + (s.port || 2124))}</span>`; }).catch(() => {});
    japi('/api/recent').then(r => {
      const it = (r.items || []).slice(0, 6);
      $('#d-rec').innerHTML = it.map(x => `<div class="item"><div class="ic">${icon(isImg(x.path) ? 'image' : 'film')}</div><div class="m"><div class="tt">${esc(x.name)}</div><div class="st">${esc(x.path)}</div></div>
        <button class="btn icon acc" data-play="${esc(x.path)}" title="Play on PS5">${icon('play')}</button></div>`).join('') || '<div class="empty">Nothing played yet</div>';
    }).catch(() => { $('#d-rec').innerHTML = '<div class="empty">Not available</div>'; });
    v.onclick = e => { const b = e.target.closest('[data-play]'); if (b) playOnPs5(b.dataset.play); const c = e.target.closest('[data-cmd]'); if (c) cmd(c.dataset.cmd, c.dataset.x || '').then(statusTick); };

    this.poll(); // v8.78: transfers at once, not after the first 2 s refresh
  },
  onStatus(s) {
    const el = $('#d-np'); if (!el) return;
    const pct = s.duration > 0 ? Math.min(100, 100 * s.position / s.duration) : 0;
    el.innerHTML = s.title ? `<h2>${icon(s.playing ? 'play' : 'pause')}${s.playing ? 'Now playing' : 'Paused'}</h2>
      <div class="np"><div class="art">${icon('film')}</div><div class="m" style="min-width:0;flex:1"><div class="t">${esc(s.title)}</div>
      <div class="s">${mmss(s.position)}${s.duration > 0 ? ' / ' + mmss(s.duration) : ''}</div><div class="bar"><i style="width:${pct}%"></i></div></div></div>
      <div class="ctrls"><button class="btn" data-cmd="seek" data-x="&v=-10">${icon('back10')}10s</button>
      <button class="btn acc" data-cmd="pause">${icon(s.playing ? 'pause' : 'play')}${s.playing ? 'Pause' : 'Play'}</button>
      <button class="btn" data-cmd="seek" data-x="&v=10">10s${icon('fwd10')}</button><button class="btn danger" data-cmd="stop">${icon('stop')}Stop</button></div>`
      : `<h2>${icon('play')}Now playing</h2><div class="empty">Nothing is playing on the PS5. Send a link or pick something from Recent.</div>`;
  },
  poll() {
    Promise.all([japi('/api/downloads').catch(() => []), japi('/api/torrent/list').catch(() => ({}))]).then(([dl, tr]) => {
      const el = $('#d-tr'); if (!el) return;
      const act = (dl || []).filter(dlActive);
      const tor = ((tr && tr.items) || []).filter(t => t.name);
      const rows = act.slice(0, 3).map(d => dlRow(d, false)).concat(tor.slice(0, 2).map(t => torRow(t, false)));
      el.innerHTML = rows.join('') || '<div class="empty">No active downloads or torrents</div>';
    });
  }
};

const BITS = {up: '10', down: '40', left: '80', right: '20', confirm: '4000', back: '2000', west: '8000', north: '1000', menu: '8',
  l1: '400', r1: '800', l2: '100', r2: '200', l3: '2', r3: '4', touch: '10000'};
P.remote = {
  title: 'Remote', icon: 'pad',
  render(v) {
    const k = (id, label, cls = '') => `<div class="rk ${cls}" data-k="${id}">${label}</div>`;
    v.innerHTML = `<div class="remote">
      <div class="rrow">${k('l2', 'L2')}${k('l1', 'L1')}${k('r1', 'R1')}${k('r2', 'R2')}</div>
      <div class="rpad">
        <div class="dpad"><span></span>${k('up', '&#9650;')}<span></span>${k('left', '&#9664;')}<span></span>${k('right', '&#9654;')}<span></span>${k('down', '&#9660;')}<span></span></div>
        <div class="face"><span></span>${k('north', '&#9651;')}<span></span>${k('west', '&#9633;')}<span></span>${k('back', '&#9675;')}<span></span>${k('confirm', '&#10005;')}<span></span></div>
      </div>
      <div class="rsticks"><div class="stick" data-s="l"><i></i></div><div class="tpad">Touchpad<br><small>tap = click &middot; swipe = arrows</small></div><div class="stick" data-s="r"><i></i></div></div>
      <div class="rrow">${k('l3', 'L3')}${k('touch', 'Touch')}${k('menu', 'Options')}${k('r3', 'R3')}</div>
      <div class="ctrls" style="justify-content:center"><button class="btn" id="r-home">${icon('home')}PS Play home</button></div>
      <p class="dim" style="text-align:center;margin:0">On a computer the arrow keys, Enter, Esc and Backspace work too.</p></div>`;
    let mask = 0, tmr = 0; const st = {lx: 128, ly: 128, rx: 128, ry: 128}; // v9.24: sticks keep the pressed buttons
    const send = m => { mask = parseInt(m, 16) || 0; fetch('/api/pad?mask=' + m).catch(() => {}); };
    const hx = n => n.toString(16);
    const push = () => { if (tmr) return; tmr = setTimeout(() => { tmr = 0;
      fetch(`/api/pad?mask=${hx(mask)}&lx=${hx(st.lx)}&ly=${hx(st.ly)}&rx=${hx(st.rx)}&ry=${hx(st.ry)}`).catch(() => {}); }, 40); };
    $$('.stick', v).forEach(s => { const knob = s.firstElementChild, sd = s.dataset.s;
      const set = (x, y) => { knob.style.transform = `translate(${x * 38}px,${y * 38}px)`; st[sd + 'x'] = Math.round(128 + x * 127); st[sd + 'y'] = Math.round(128 + y * 127); push(); };
      const mv = e => { const r = s.getBoundingClientRect(); let x = (e.clientX - r.left - r.width / 2) / (r.width / 2), y = (e.clientY - r.top - r.height / 2) / (r.height / 2);
        const l = Math.hypot(x, y); if (l > 1) { x /= l; y /= l; } set(x, y); };
      s.addEventListener('pointerdown', e => { e.preventDefault(); s.setPointerCapture(e.pointerId); mv(e); });
      s.addEventListener('pointermove', e => { if (s.hasPointerCapture(e.pointerId)) mv(e); });
      ['pointerup', 'pointercancel'].forEach(t => s.addEventListener(t, () => set(0, 0)));
    });
    const tp = $('.tpad', v); let t0 = null;
    tp.addEventListener('pointerdown', e => { e.preventDefault(); t0 = {x: e.clientX, y: e.clientY}; tp.classList.add('press'); });
    tp.addEventListener('pointerup', e => { tp.classList.remove('press'); if (!t0) return; const dx = e.clientX - t0.x, dy = e.clientY - t0.y; t0 = null;
      const id = Math.hypot(dx, dy) < 30 ? 'touch' : Math.abs(dx) > Math.abs(dy) ? (dx > 0 ? 'right' : 'left') : (dy > 0 ? 'down' : 'up');
      send(BITS[id]); setTimeout(() => send('0'), 90); if (navigator.vibrate) navigator.vibrate(8); });
    $$('.rk', v).forEach(b => {
      const m = BITS[b.dataset.k];
      const down = e => { e.preventDefault(); b.classList.add('press'); send(m); if (navigator.vibrate) navigator.vibrate(8); };
      const up = () => { if (!b.classList.contains('press')) return; b.classList.remove('press'); send('0'); };
      b.addEventListener('pointerdown', down); ['pointerup', 'pointercancel', 'pointerleave'].forEach(t => b.addEventListener(t, up));
    });
    $('#r-home').onclick = () => cmd('home');
    this.keys = e => {
      const map = {ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right', Enter: 'confirm', Escape: 'back', Backspace: 'back'};
      const id = map[e.key]; if (!id || e.target.tagName === 'INPUT') return;
      e.preventDefault(); const b = $(`.rk[data-k="${id}"]`, v);
      if (e.type === 'keydown' && !e.repeat) { b && b.classList.add('press'); send(BITS[id]); }
      if (e.type === 'keyup') { b && b.classList.remove('press'); send('0'); }
    };
    document.addEventListener('keydown', this.keys); document.addEventListener('keyup', this.keys);
  },
  leave() { document.removeEventListener('keydown', this.keys); document.removeEventListener('keyup', this.keys); }
};

const FS = {path: localStorage.getItem('fs.path') || '', grid: localStorage.getItem('fs.grid') === '1'};
P.files = {
  title: 'Files', icon: 'folder',
  render(v) {
    v.innerHTML = `<div id="f-root"><div class="row" style="margin-bottom:12px;flex-wrap:wrap">
      <button class="btn icon" id="f-up" title="Up">${icon('up')}</button><div class="crumbs" id="f-cr" style="flex:1;margin:0"></div>
      <button class="btn sm" id="f-new">${icon('plus')}Folder</button><label class="btn sm acc">${icon('up')}Upload<input type="file" id="f-in" multiple hidden></label>
      <button class="btn icon" id="f-view" title="Grid / list">${icon(FS.grid ? 'log' : 'grid')}</button></div>
      <div id="f-list"><div class="skel"></div></div><div class="drop" id="f-drop">Drop files here to upload them to this folder</div></div>`;
    $('#f-up').onclick = () => { const p = FS.path.replace(/\/[^/]*$/, ''); this.open(p === FS.path ? '' : p); };
    $('#f-view').onclick = () => { FS.grid = !FS.grid; localStorage.setItem('fs.grid', FS.grid ? '1' : '0'); this.render(v); };
    $('#f-new').onclick = () => { const n = prompt('New folder name'); if (n) jpost('/api/fs/op', {op: 'mkdir', src: FS.path + '/' + n}).then(() => this.load()); };
    if (FS.clip) { const b = document.createElement('button'); b.className = 'btn acc'; b.innerHTML = icon('plus') + 'Paste ' + esc(FS.clip.n);
      b.onclick = () => jpost('/api/fs/op', {op: 'paste', dst: FS.path}).then(() => { toast(FS.clip.cut ? 'Moved' : 'Copied'); FS.clip = null; this.load(); b.remove(); });
      $('#f-new').after(b); }
    $('#f-in').onchange = e => this.upload([...e.target.files]);
    const dz = $('#f-drop'), root = $('#f-root'); // listeners on the page's own element: they go away with it
    ['dragenter', 'dragover'].forEach(t => root.addEventListener(t, e => { e.preventDefault(); dz.classList.add('over'); }));
    ['dragleave', 'drop'].forEach(t => root.addEventListener(t, e => { e.preventDefault(); dz.classList.remove('over'); }));
    root.addEventListener('drop', e => { if (e.dataTransfer && e.dataTransfer.files.length) this.upload([...e.dataTransfer.files]); });
    v.onclick = e => { const it = e.target.closest('[data-p]'); if (!it) return; it.dataset.d === '1' ? this.open(it.dataset.p) : this.fileSheet(it.dataset.p, it.dataset.n); };
    this.load();
  },
  open(p) { FS.path = p; localStorage.setItem('fs.path', p); this.load(); },
  load() {
    japi('/api/fs?path=' + enc(FS.path)).then(r => {
      FS.path = r.path ?? FS.path;
      const parts = FS.path.split('/').filter(Boolean); let acc = '';
      $('#f-cr').innerHTML = `<a href="#" data-cr="">${icon('home')}</a>` + parts.map(p => { acc += '/' + p; return `<span class="dim">/</span><a href="#" data-cr="${esc(acc)}">${esc(p)}</a>`; }).join('');
      $$('#f-cr [data-cr]').forEach(a => a.onclick = e => { e.preventDefault(); this.open(a.dataset.cr); });
      const items = r.items || [];
      if (!items.length) { $('#f-list').innerHTML = '<div class="empty">This folder is empty</div>'; return; }
      const th = it => !it.dir && isImg(it.name) ? `<img loading="lazy" src="/api/fs/get?inline=1&path=${enc(it.path)}">` : icon(it.dir ? 'folder' : isMedia(it.name) ? 'film' : 'file');
      $('#f-list').innerHTML = FS.grid
        ? `<div class="fgrid">${items.map(it => `<div class="fcell" data-p="${esc(it.path)}" data-d="${it.dir ? 1 : 0}" data-n="${esc(it.name)}"><div class="ph">${th(it)}</div><div class="fn">${esc(it.name)}</div></div>`).join('')}</div>`
        : `<div class="list">${items.map(it => `<div class="item" data-p="${esc(it.path)}" data-d="${it.dir ? 1 : 0}" data-n="${esc(it.name)}" style="cursor:pointer"><div class="ic">${th(it)}</div>
           <div class="m"><div class="tt">${esc(it.name)}</div><div class="st">${it.dir ? 'Folder' : fmtB(it.size)}</div></div></div>`).join('')}</div>`;
    }).catch(() => { $('#f-list').innerHTML = '<div class="empty">Could not read this folder</div>'; });
  },
  fileSheet(p, n) {
    sheet(`<h3>${esc(n)}</h3><div class="list">
      ${isMedia(n) ? `<button class="btn acc" data-a="play">${icon('play')}Play on the PS5</button>` : ''}
      <a class="btn" href="/api/fs/get?path=${enc(p)}" download>${icon('down')}Download to this device</a>
      <button class="btn" data-a="ren">${icon('log')}Rename</button>
      <button class="btn" data-a="copy">${icon('file')}Copy</button><button class="btn" data-a="cut">${icon('folder')}Move</button>
      ${/\.(zip|rar|7z|tar|gz|tgz|bz2|xz|zst|iso|cab|cbz|cbr|cb7)$/i.test(n) ? `<button class="btn" data-a="ext">${icon('down')}Extract on the console</button>` : ''}
      ${/\.(pkg|ttf|otf)$/i.test(n) ? `<button class="btn" data-a="inst">${icon('plus')}Install on the console</button>` : ''}
      <button class="btn danger" data-a="del">${icon('trash')}Delete</button>
      <button class="btn ghost" data-close>Close</button></div>`);
    $('#sheet-box').onclick = e => {
      const a = e.target.closest('[data-a]'); if (!a) return;
      if (a.dataset.a === 'play') { playOnPs5(p); sheetClose(); }
      if (a.dataset.a === 'ren') { const nn = prompt('New name', n); if (nn && nn !== n) { // v8.97: ask before replacing an existing file
        const dst = p.replace(/[^/]*$/, '') + nn;
        const go = mode => fetch('/api/fs/op', {method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'}, body: 'op=rename&src=' + enc(p) + '&dst=' + enc(dst) + (mode ? '&mode=' + mode : '')}).then(need_login);
        go('').then(r => r.status === 409 ? (confirm('"' + nn + '" already exists here. Replace it?') ? go('replace') : null) : r)
          .then(r => { if (r && !r.ok) toast('Rename failed', 'err'); sheetClose(); this.load(); }).catch(() => toast('Rename failed', 'err'));
      } }
      if (a.dataset.a === 'del' && confirm('Delete ' + n + '?')) jpost('/api/fs/op', {op: 'delete', src: p}).then(() => { sheetClose(); toast('Deleted'); this.load(); });
      if (a.dataset.a === 'copy' || a.dataset.a === 'cut') jpost('/api/fs/op', {op: a.dataset.a, src: p}).then(() => { FS.clip = {p, n, cut: a.dataset.a === 'cut'}; sheetClose(); toast((FS.clip.cut ? 'Move' : 'Copy') + ': open the destination folder and press Paste'); this.load(); });
      if (a.dataset.a === 'ext') jpost('/api/fs/op', {op: 'extract', src: p}).then(() => { sheetClose(); toast('Extracting on the console into "' + n.replace(/\.[^.]*$/, '') + '_extracted"'); setTimeout(() => this.load(), 3000); });
      if (a.dataset.a === 'inst') jpost('/api/fs/op', {op: 'install', src: p}).then(r => { sheetClose(); toast(r.ok === false ? 'Install failed' : 'Installing on the console'); });
    };
  },
  upload(files) {
    if (!FS.path) { toast('Open a folder first', 'err'); return; }
    let seq = Promise.resolve();
    files.forEach(f => { seq = seq.then(() => new Promise((res, rej) => {
      const x = new XMLHttpRequest(); x.open('POST', '/upload/fs?dir=' + enc(FS.path), true); x.setRequestHeader('X-Filename', encodeURIComponent(f.name)); x.setRequestHeader('X-Filename-Encoding', 'uri'); // v8.97: the original name, any language
      const t = document.createElement('div'); t.className = 'toast'; $('#toasts').appendChild(t);
      x.upload.onprogress = e => { if (e.lengthComputable) t.textContent = 'Uploading ' + f.name + ' - ' + Math.round(e.loaded * 100 / e.total) + '%'; };
      x.onload = () => { t.remove(); res(); }; x.onerror = () => { t.remove(); toast('Upload failed: ' + f.name, 'err'); rej(); }; x.send(f);
    })); });
    seq.then(() => { toast('Upload complete', 'ok'); this.load(); }).catch(() => this.load());
  }
};

const DLS = {queued: 'Queued', active: 'Downloading', paused: 'Paused', done: 'Completed', error: 'Error', canceled: 'Canceled'}; // v8.78: the server sends text states
const dlActive = d => d.state === 'queued' || d.state === 'active' || d.state === 'paused';
const dlDone = d => d.state === 'done', dlBad = d => d.state === 'error' || d.state === 'canceled';
function dlRow(d, ctl = true) {
  const pct = d.total > 0 ? Math.min(100, Math.round(100 * d.have / d.total)) : 0;
  return `<div class="item"><div class="ic">${icon('down')}</div><div class="m"><div class="tt">${esc(d.label || ('Download ' + d.id))}</div>
    <div class="st"><span class="${dlDone(d) ? 'ok' : dlBad(d) ? 'err' : ''}">${DLS[d.state] || 'State ' + d.state}</span> &middot; ${fmtB(d.have)}${d.total > 0 ? ' / ' + fmtB(d.total) : ''}${d.kbps > 0 ? ' &middot; ' + Math.round(d.kbps) + ' KB/s' : ''}</div>
    ${dlActive(d) ? `<div class="bar"><i style="width:${pct}%"></i></div>` : ''}</div>
    ${ctl ? (!dlActive(d) ? `<button class="btn icon ghost" data-rm="${d.id}" title="Remove">${icon('x')}</button>` : `<button class="btn icon ghost" data-cancel="${d.id}" title="Cancel">${icon('stop')}</button>`) : ''}</div>`;
}
function torRow(t, ctl = true) {
  return `<div class="item"><div class="ic">${icon('magnet')}</div><div class="m"><div class="tt">${esc(t.name)}</div>
    <div class="st">${t.progress || 0}% &middot; ${t.peers || 0} peers &middot; ${Math.round(t.speed_kbps || 0)} KB/s${t.paused ? ' &middot; paused' : ''}</div><div class="bar"><i style="width:${t.progress || 0}%"></i></div></div>
    ${ctl && t.slot >= 0 ? `<button class="btn icon ghost" data-tp="${t.paused ? 'resume' : 'pause'}:${t.slot}">${icon(t.paused ? 'play' : 'pause')}</button><button class="btn icon ghost" data-ts="${t.slot}">${icon('stop')}</button>` : ''}</div>`;
}
P.downloads = {
  title: 'Downloads', icon: 'down',
  render(v) {
    v.innerHTML = `<div class="card"><div class="row"><input class="input" id="dl-url" placeholder="Direct link, magnet or .torrent URL"><button class="btn acc" id="dl-add">${icon('plus')}Add</button></div></div>
      <div id="dl-sec"><div class="skel" style="margin-top:16px"></div></div>
      <div class="section-h">${icon('search')}Search torrents</div>
      <div class="row"><input class="input" id="tq" placeholder="Search..."><button class="btn" id="tgo">${icon('search')}</button></div><div class="list" id="tres" style="margin-top:10px"></div>`;
    $('#dl-add').onclick = () => { sendLink($('#dl-url').value); $('#dl-url').value = ''; setTimeout(() => this.poll(), 800); };
    const search = () => { const q = $('#tq').value.trim(); if (!q) return; $('#tres').innerHTML = '<div class="skel"></div>';
      japi('/api/torrent/search?q=' + enc(q)).then(r => { this.res = r.items || [];
        $('#tres').innerHTML = this.res.map((t, i) => `<div class="item"><div class="ic">${icon('magnet')}</div><div class="m"><div class="tt">${esc(t.name)}</div><div class="st">${esc(t.size || '')} &middot; ${t.seeds || 0} seeds</div></div><button class="btn icon acc" data-add="${i}">${icon('plus')}</button></div>`).join('') || '<div class="empty">No results</div>';
      }).catch(() => { $('#tres').innerHTML = '<div class="empty">Search not available</div>'; }); };
    $('#tgo').onclick = search; $('#tq').onkeydown = e => { if (e.key === 'Enter') search(); };
    v.onclick = e => {
      const c = e.target.closest('[data-cancel]'), r = e.target.closest('[data-rm]'), tp = e.target.closest('[data-tp]'), ts = e.target.closest('[data-ts]'), a = e.target.closest('[data-add]'), cl = e.target.closest('#dl-clear');
      if (c) jpost('/api/downloads/cancel', {id: c.dataset.cancel}).then(() => this.poll());
      if (r) jpost('/api/downloads/remove', {id: r.dataset.rm}).then(() => this.poll());
      if (cl) jpost('/api/downloads/clear_finished', {}).then(() => this.poll());
      if (tp) { const [op, sl] = tp.dataset.tp.split(':'); japi('/api/torrent/ctl?slot=' + sl + '&op=' + op).then(() => this.poll()); }
      if (ts) japi('/api/torrent/ctl?slot=' + ts.dataset.ts + '&op=stop').then(() => { toast('Torrent stopped'); this.poll(); });
      if (a && this.res) post('/magnet', {url: this.res[+a.dataset.add].magnet}).then(() => { toast('Torrent added', 'ok'); setTimeout(() => this.poll(), 1500); });
    };
    this.poll();
  },
  poll() {
    Promise.all([japi('/api/downloads').catch(() => []), japi('/api/torrent/list').catch(() => ({}))]).then(([dl, tr]) => {
      const el = $('#dl-sec'); if (!el) return;
      dl = dl || []; const tor = ((tr && tr.items) || []).filter(t => t.name);
      const act = dl.filter(dlActive), done = dl.filter(dlDone), bad = dl.filter(dlBad);
      const sec = (t, n, body, extra = '') => `<div class="section-h">${t}<span class="n">${n}</span><span style="flex:1"></span>${extra}</div><div class="list">${body}</div>`;
      el.innerHTML = sec('In progress', act.length, act.map(d => dlRow(d)).join('') || '<div class="empty">Nothing downloading</div>')
        + sec('Torrents', tor.length, tor.map(t => torRow(t)).join('') || '<div class="empty">No active torrents</div>')
        + sec('Completed', done.length, done.map(d => dlRow(d)).join('') || '<div class="empty">No completed downloads</div>', done.length ? '<button class="btn sm ghost" id="dl-clear">Clear</button>' : '')
        + sec('Failed', bad.length, bad.map(d => dlRow(d)).join('') || '<div class="empty">None</div>');
    });
  }
};

const CH = {items: [], g: '', q: ''};
P.iptv = {
  title: 'IPTV', icon: 'tv',
  render(v) {
    v.innerHTML = `<div class="row" style="flex-wrap:wrap;margin-bottom:14px"><input class="input" id="c-q" placeholder="Search channels"><select class="input" id="c-g"><option value="">All groups</option></select>
      <button class="btn" id="c-rl">${icon('refresh')}Reload</button><button class="btn" id="c-up">${icon('down')}Upload M3U</button><button class="btn ghost" id="c-epg">${icon('tv')}Guide address</button></div>
      <div id="c-list" class="list"><div class="skel"></div></div><div class="section-h">Playlists</div><div id="c-pl" class="list"></div>`;
    $('#c-q').oninput = e => { CH.q = e.target.value.toLowerCase(); this.draw(); };
    $('#c-g').onchange = e => { CH.g = e.target.value; this.draw(); };
    $('#c-up').onclick = () => uploadTo('iptv', '.m3u,.m3u8', () => api('/api/iptv_reload').then(() => { toast('Playlist added'); setTimeout(() => this.load(), 1500); })); // v1.005: upload M3U to the IPTV folder
    $('#c-rl').onclick = () => api('/api/iptv_reload').then(() => { toast('Reloading the lists...'); setTimeout(() => this.load(), 2500); });
    v.onclick = e => { const c = e.target.closest('[data-ch]'); if (c) this.guide(+c.dataset.ch); }; // v8.80: the channel's programme first
    $('#c-epg').onclick = () => { sheet(`<h3>TV guide (XMLTV) address</h3><p class="dim">The guide shows what is on now and next under every channel.</p>
      <input class="input" id="g-u" placeholder="https://.../guide.xml.gz" style="width:100%"><div class="ctrls"><button class="btn acc" id="g-s">Save</button><button class="btn ghost" data-close>Close</button></div>`);
      $('#g-s').onclick = () => { const u = $('#g-u').value.trim(); if (!u) return; post('/epg', {url: u}).then(() => { toast('Guide address saved: loading the guide on the PS5', 'ok'); sheetClose(); setTimeout(() => this.loadNow(), 8000); }); }; };
    clearInterval(CH.t); CH.t = setInterval(() => { if (ROUTE.name === 'iptv' && !document.hidden) this.loadNow(); }, 60000);
    this.load();
    japi('/api/iptv_playlists').then(l => { $('#c-pl').innerHTML = (l || []).map(p => `<div class="item"><div class="ic">${icon('tv')}</div><div class="m"><div class="tt">${esc(p.name)}</div><div class="st">${esc(p.path)}</div></div><span class="dim">${fmtB(p.size)}</span></div>`).join('') || '<div class="empty">No playlists</div>'; }).catch(() => {});
  },
  load() {
    japi('/api/iptv_channels').then(r => { CH.items = r.items || [];
      // v10.02: the console loads its lists when asked: while it is still loading, try again (up to ~20 s)
      if (!CH.items.length && (this.tries = (this.tries || 0) + 1) < 8) { $('#c-list').innerHTML = '<div class="empty">Loading the channels on the PS5...</div>'; setTimeout(() => { if (ROUTE.name === 'iptv') this.load(); }, 2500); return; }
      this.tries = 0;
      const gs = [...new Set(CH.items.map(c => c.g).filter(Boolean))].sort();
      $('#c-g').innerHTML = '<option value="">All groups (' + CH.items.length + ')</option>' + gs.map(g => `<option>${esc(g)}</option>`).join('');
      $('#c-g').value = CH.g; this.draw(); this.loadNow(); }).catch(() => { $('#c-list').innerHTML = '<div class="empty">No channels: add a playlist on the PS5 or upload one</div>'; });
  },
  loadNow() { // v8.80: what is on now under every channel
    japi('/api/v2/epgnow?from=0&n=800').then(a => { CH.now = {}; (a || []).forEach(x => { CH.now[x.i] = x; }); this.draw(); }).catch(() => {});
  },
  guide(i) {
    const c = CH.items.find(x => x.i === i) || {n: 'Channel'};
    sheet(`<h3>${esc(c.n)}</h3><div id="g-list" class="list"><div class="skel"></div></div>
      <div class="ctrls"><button class="btn acc" id="g-play">${icon('play')}Watch on the PS5</button><button class="btn ghost" data-close>Close</button></div>`);
    $('#g-play').onclick = () => api('/api/iptv_play?i=' + i).then(() => { toast('Channel on the PS5', 'ok'); sheetClose(); });
    japi('/api/v2/epg?i=' + i + '&h=12').then(r => {
      const el = $('#g-list'); if (!el) return;
      const hm = t => new Date(t * 1000).toLocaleTimeString([], {hour: '2-digit', minute: '2-digit'});
      const it = (r.items || []).filter(x => x.e > r.now);
      el.innerHTML = it.map(x => { const on = x.s <= r.now && r.now < x.e, pct = on ? Math.round(100 * (r.now - x.s) / Math.max(1, x.e - x.s)) : 0;
        return `<div class="item${on ? ' on-air' : ''}"><div class="ic tm">${hm(x.s)}</div><div class="m"><div class="tt">${esc(x.t)}</div>
          <div class="st">${on ? 'On now &middot; until ' + hm(x.e) : hm(x.s) + ' - ' + hm(x.e)}</div>${on ? `<div class="bar"><i style="width:${pct}%"></i></div>` : ''}</div></div>`; }).join('')
        || '<div class="empty">No programme information for this channel. Set the guide address with "Guide address".</div>';
    }).catch(() => { const el = $('#g-list'); if (el) el.innerHTML = '<div class="empty">Guide not available</div>'; });
  },
  draw() {
    const l = CH.items.filter(c => (!CH.q || (c.n || '').toLowerCase().includes(CH.q)) && (!CH.g || c.g === CH.g)).slice(0, 300);
    $('#c-list').innerHTML = l.map(c => `<div class="item" data-ch="${c.i}" style="cursor:pointer"><div class="ic">${c.l ? `<img loading="lazy" src="${esc(c.l)}" onerror="this.remove()">` : icon('tv')}</div>
      <div class="m"><div class="tt">${esc(c.n)}</div>${(CH.now || {})[c.i] ? `<div class="st"><b class="acc-t">${esc(CH.now[c.i].now)}</b>${CH.now[c.i].next ? ' &middot; then ' + esc(CH.now[c.i].next) : ''}</div>${CH.now[c.i].p >= 0 ? `<div class="bar thin"><i style="width:${CH.now[c.i].p}%"></i></div>` : ''}` : `<div class="st">${esc(c.g || '')}</div>`}</div>${icon('play')}</div>`).join('') || '<div class="empty">No channels</div>';
  }
};

P.cast = {
  title: 'Cast', icon: 'cast',
  render(v, q) {
    const u = q.get('url') || '';
    const bm = `javascript:(function(){location.href='${location.protocol}//${location.host}/#/send?url='+encodeURIComponent(location.href)})()`;
    v.innerHTML = `<div class="grid">
      <div class="card span2"><h2>${icon('link')}${u ? 'Received a link' : 'Play or download a link'}</h2>
        <input class="input" id="s-u" value="${esc(u)}" placeholder="Video URL, YouTube, direct file, magnet" style="width:100%">
        <div class="ctrls"><button class="btn acc" id="s-play">${icon('play')}Play on the PS5</button><button class="btn" id="s-dl">${icon('down')}Download on the PS5</button></div>
        <p class="dim" id="s-kind"></p></div>
      <div class="card"><h2>${icon('link')}Send from any page</h2><p>Drag this button to your bookmarks bar (on a phone: copy it into a new bookmark). On any page, tap it to send the page to PS Play.</p>
        <p><a class="btn acc" href="${esc(bm)}">Send to PS Play</a></p><p class="dim">Bookmark address:</p>
        <textarea class="input" id="s-bm" readonly rows="3" style="width:100%;box-sizing:border-box;font-family:monospace;font-size:12px">${esc(bm)}</textarea>
        <div class="ctrls"><button class="btn sm" id="s-bmc">${icon('log')}Copy</button></div></div>
      <div class="card"><h2>${icon('cast')}Cast from apps</h2><p>PS Play is also a DLNA receiver: in BubbleUPnP, Web Video Caster or Windows "Cast to device" choose <b>PS5 (PS Play)</b>.</p>
        <button class="btn" id="s-dlna">${icon('search')}Find media servers on the PS5</button></div></div>`;
    const kind = () => { const x = $('#s-u').value.trim(); $('#s-kind').textContent = x ? 'Looks like: ' + {magnet: 'a magnet (torrent)', torrent: 'a .torrent file', media: 'a video or song', file: 'a file to download'}[kindOf(x)] : ''; };
    $('#s-u').oninput = kind; kind();
    $('#s-play').onclick = () => { const x = $('#s-u').value.trim(); if (x) playOnPs5(x); };
    $('#s-dl').onclick = () => sendLink($('#s-u').value);
    $('#s-dlna').onclick = () => japi('/api/dlna_scan').then(() => toast('Searching for media servers...', 'ok'));
    $('#s-bmc').onclick = () => copyText(bm);
  }
};

// v9.18: Jailbreak News sites - the same file the console reads (one RSS link per line)
P.news = {
  title: 'News sites', icon: 'log',
  FILE: '/data/ps_play/config/news_feeds.txt',
  PRESETS: [['Wololo', 'https://wololo.net/feed/'], ['PSXHax', 'https://www.psxhax.com/forums/-/index.rss']],
  render(v) {
    v.innerHTML = `<div class="card"><p class="muted">The RSS feeds of Jailbreak News on the PS5. Press Triangle there to see the change.</p>
      <div id="nw-list" class="list"><div class="skel"></div></div>
      <div class="row" style="margin-top:12px;gap:8px"><input id="nw-url" class="input" placeholder="https://site/feed/" style="flex:1">
      <button class="btn acc" id="nw-add">${icon('plus')}Add</button></div>
      <div class="row" style="margin-top:8px"><button class="btn sm" id="nw-reset">Built-in sites</button></div></div>`;
    this.feeds = [];
    this.load();
    $('#nw-add').onclick = () => { const u = $('#nw-url').value.trim(); if (!/^https?:\/\//.test(u)) { toast('A feed link starts with http:// or https://', 'err'); return; }
      if (!this.feeds.includes(u)) this.feeds.push(u); $('#nw-url').value = ''; this.save(); };
    $('#nw-reset').onclick = () => { this.feeds = this.PRESETS.map(p => p[1]); this.save(); };
    v.onclick = e => { const t = e.target.closest('[data-tg]'), r = e.target.closest('[data-rm]');
      if (t) { const u = t.dataset.tg; this.feeds = this.feeds.includes(u) ? this.feeds.filter(x => x !== u) : [...this.feeds, u]; this.save(); }
      else if (r) { this.feeds = this.feeds.filter(x => x !== r.dataset.rm); this.save(); } };
  },
  load() {
    api('/api/fs/get?inline=1&path=' + enc(this.FILE)).then(t => { this.feeds = t.split(/\r?\n/).filter(l => /^http/.test(l)); if (!this.feeds.length) this.feeds = this.PRESETS.map(p => p[1]); this.draw(); }) // v9.18: no file = the built-in sites
      .catch(() => { this.feeds = this.PRESETS.map(p => p[1]); this.draw(); });
  },
  draw() {
    const active = this.feeds.length ? this.feeds : this.PRESETS.map(p => p[1]); // empty file = the built-in sites
    const own = active.filter(u => !this.PRESETS.some(p => p[1] === u)).map(u => [u.replace(/^https?:\/\//, '').split('/')[0], u, true]);
    $('#nw-list').innerHTML = [...this.PRESETS, ...own].map(([n, u, mine]) => `<div class="item"><div style="flex:1;min-width:0"><b>${esc(n)}</b>
      <div class="muted sm" style="overflow:hidden;text-overflow:ellipsis">${esc(u)}</div></div>${mine
      ? `<button class="btn sm" data-rm="${esc(u)}">${icon('trash')}Remove</button>`
      : `<button class="btn sm ${active.includes(u) ? 'acc' : ''}" data-tg="${esc(u)}">${active.includes(u) ? 'On' : 'Off'}</button>`}</div>`).join('');
  },
  save() {
    if (!this.feeds.length) this.feeds = []; // nothing left = the built-in sites on the console
    fetch('/upload/fs?dir=' + enc('/data/ps_play/config'), {method: 'POST', headers: {'X-Filename': encodeURIComponent('news_feeds.txt'), 'X-Filename-Encoding': 'uri'},
      body: this.feeds.join('\n') + '\n'}).then(need_login).then(r => { if (!r.ok) throw new Error(); toast('Saved - press Triangle in Jailbreak News', 'ok'); this.draw(); })
      .catch(() => toast('Could not save', 'err'));
  }
};

P.logs = {
  title: 'Logs', icon: 'log',
  render(v) {
    v.innerHTML = `<div class="row" style="flex-wrap:wrap"><select class="input" id="l-sel" style="flex:1"></select><button class="btn acc" id="l-go">Open</button><a class="btn" href="/logs.tar">${icon('down')}All logs</a></div><pre class="log" id="l-view">Pick a log</pre>`;
    japi('/api/logs').then(l => { $('#l-sel').innerHTML = (l || []).map(x => `<option>${esc(x)}</option>`).join(''); }).catch(() => {});
    $('#l-go').onclick = () => { const p = $('#l-sel').value; if (!p) return; $('#l-view').textContent = 'Loading...';
      api('/api/logs?p=' + enc(p)).then(t => { const el = $('#l-view'); el.textContent = t || '(empty)'; el.scrollTop = el.scrollHeight; }).catch(() => { $('#l-view').textContent = '(not available)'; }); };
  }
};
/* ---------- phase 2 (v8.79): library, settings, shop - through the app bridge /api/v2 ---------- */
const wbGet = k => japi('/api/v2/get?k=' + k);
const wbCmd = c => post('/api/v2/cmd', {c});
const isAudio = n => /\.(mp3|flac|m4a|aac|ogg|opus|wav)$/i.test(n || '');
const LIB = {tab: localStorage.getItem('lib.tab') || 'games', q: ''};
P.library = {
  title: 'Library', icon: 'film',
  render(v) {
    const tabs = [['games', 'pad', 'Games'], ['music', 'music', 'Music'], ['videos', 'film', 'Videos'], ['photos', 'image', 'Photos']];
    v.innerHTML = `<div class="row" style="flex-wrap:wrap;margin-bottom:14px"><div class="seg" id="lb-tabs">${tabs.map(([t, ic, n]) => `<button class="btn sm ${LIB.tab === t ? 'acc' : ''}" data-t="${t}">${icon(ic)}${n}</button>`).join('')}</div>
      <input class="input" id="lb-q" placeholder="Search" style="flex:1;min-width:160px" value="${esc(LIB.q)}"></div><div id="lb-list"><div class="skel"></div></div>`;
    $('#lb-tabs').onclick = e => { const b = e.target.closest('[data-t]'); if (!b) return; LIB.tab = b.dataset.t; localStorage.setItem('lib.tab', LIB.tab); this.render(v); };
    $('#lb-q').oninput = e => { LIB.q = e.target.value.toLowerCase(); this.draw(); };
    v.onclick = e => {
      const g = e.target.closest('[data-launch]'); if (g) wbCmd('launch|' + g.dataset.launch).then(() => toast('Starting the game on the PS5', 'ok'));
      const m = e.target.closest('[data-song]'); if (m) wbCmd('music|' + m.dataset.song).then(() => toast('Playing on the PS5', 'ok'));
      const p = e.target.closest('[data-play]'); if (p) playOnPs5(p.dataset.play);
      const al = e.target.closest('[data-album]'); if (al) this.album(al.dataset.album, al.dataset.n);
      if (e.target.closest('#lb-back')) { this.photos = null; this.avVideos = null; this.draw(); }
      const ph = e.target.closest('[data-ph]'); if (ph) this.viewer(+ph.dataset.ph);
      if (e.target.closest('#lb-scan')) wbCmd('musicscan').then(() => { toast('Looking for music on the PS5...'); setTimeout(() => this.load(), 3000); });
    };
    this.data = null; this.load();
  },
  load() {
    const k = LIB.tab;
    this.photos = null;
    const p = k === 'photos' ? japi('/api/gallery/albums') : k === 'videos' ? japi('/api/ms/recent').then(l => (l || []).filter(x => ['video', 'stream', 'iptv'].includes(x.type) || (isMedia(x.path) && !isAudio(x.path))).map(x => ({name: x.name, path: x.path}))) : wbGet(k);
    p.then(d => {
      if (d && d.pending) { setTimeout(() => { if (ROUTE.name === 'library' && LIB.tab === k) this.load(); }, 300); return; } // the app publishes it now (v9.33: 300 ms, was 1.2 s)
      this.data = Array.isArray(d) ? d : []; this.draw();
    }).catch(() => { const el = $('#lb-list'); if (el) el.innerHTML = '<div class="empty">Not available</div>'; });
  },
  draw() {
    const el = $('#lb-list'); if (!el || !this.data) return;
    const q = LIB.q, has = x => !q || String(x || '').toLowerCase().includes(q);
    if (LIB.tab === 'games') {
      const l = this.data.filter(g => has(g.t) || has(g.id));
      el.innerHTML = l.length ? `<div class="ggrid">${l.map(g => `<div class="gcell"><div class="gart"><span>${esc((g.t || g.id || '?').slice(0, 1))}</span>
          <img loading="lazy" alt="" src="/api/fs/get?inline=1&path=${enc('/user/appmeta/' + g.id + '/icon0.png')}" onerror="this.style.display='none'"></div>
          <div class="gt">${esc(g.t || g.id)}</div><div class="gs">${esc(g.id)}</div><button class="btn sm acc" data-launch="${esc(g.id)}">${icon('play')}Play</button></div>`).join('')}</div>`
        : `<div class="empty">${this.data.length ? 'No game matches the search' : 'No games found on the PS5'}</div>`;
    } else if (LIB.tab === 'music') {
      const l = this.data.map((s, i) => ({...s, i})).filter(s => has(s.n) || has(s.p));
      el.innerHTML = l.length ? `<div class="list">${l.slice(0, 600).map(s => `<div class="item" data-song="${s.i}" style="cursor:pointer"><div class="ic">${icon('music')}</div>
          <div class="m"><div class="tt">${esc(s.n)}</div><div class="st">${esc(s.p)}</div></div>${icon('play')}</div>`).join('')}</div>`
        : `<div class="empty">${this.data.length ? 'No song matches the search' : 'No music found yet.'}<div class="ctrls" style="justify-content:center"><button class="btn sm" id="lb-scan">${icon('refresh')}Look for music</button></div></div>`;
    } else if (LIB.tab === 'photos') { // v8.80: albums, photos, viewer
      const th = p => `/api/fs/get?inline=1&path=${enc(p)}`;
      if (this.avVideos) { // v9.01: the console's screen recordings
        el.innerHTML = `<div class="row" style="margin-bottom:12px"><button class="btn sm" id="lb-back">${icon('up')}Albums</button><b style="flex:1">${esc(this.albumName)}</b><span class="dim">${this.avVideos.length}</span></div>` +
          (this.avVideos.length ? `<div class="list">${this.avVideos.map(x => `<div class="item"><div class="ic">${icon('film')}</div><div class="m"><div class="tt">${esc(x.name)}</div><div class="st">${new Date(x.mt * 1000).toLocaleString()} &middot; ${fmtB(x.size)}</div></div>
          <a class="btn icon" href="/api/fs/get?path=${enc(x.path)}" download="${esc(x.name)}" title="Download to this device">${icon('down')}</a>
          <button class="btn icon acc" data-play="${esc(x.path)}" title="Play on PS5">${icon('play')}</button></div>`).join('')}</div>` : '<div class="empty">No screen recordings</div>');
        return;
      }
      if (this.photos) {
        el.innerHTML = `<div class="row" style="margin-bottom:12px"><button class="btn sm" id="lb-back">${icon('up')}Albums</button><b style="flex:1">${esc(this.albumName)}</b><span class="dim">${this.photos.length} photos</span></div>
          <div class="pgrid">${this.photos.map((f, i) => `<div class="pcell" data-ph="${i}"><img loading="lazy" alt="" src="${th(f.path)}"></div>`).join('')}</div>`;
        return;
      }
      const l = this.data.filter(a => has(a.name));
      el.innerHTML = l.length ? `<div class="ggrid">${l.map(a => `<div class="gcell" data-album="${esc(a.path)}" data-n="${esc(a.name)}" style="cursor:pointer"><div class="gart"><span>${icon('image')}</span>${a.cover ? `<img loading="lazy" alt="" src="${th(a.cover)}" onerror="this.style.display='none'">` : ''}</div>
          <div class="gt">${esc(a.name)}</div><div class="gs">${a.count} photos</div></div>`).join('')}</div>` : '<div class="empty">No photo albums found</div>';
    } else {
      const l = this.data.filter(x => has(x.name) || has(x.path));
      el.innerHTML = l.length ? `<div class="list">${l.map(x => `<div class="item"><div class="ic">${icon('film')}</div><div class="m"><div class="tt">${esc(x.name)}</div><div class="st">${esc(x.path)}</div></div>
          <button class="btn icon acc" data-play="${esc(x.path)}" title="Play on PS5">${icon('play')}</button></div>`).join('')}</div>` : '<div class="empty">No videos watched yet</div>';
    }
  }
};
P.library.album = function (path, name) {
  this.albumName = name; $('#lb-list').innerHTML = '<div class="skel"></div>';
  if (path.startsWith('av:')) { // v9.01: Screenshots / Screen recordings, newest first
    const vid = path === 'av:video';
    japi('/api/gallery/av?k=' + (vid ? 'video' : 'photo')).then(r => {
      const items = r.items || [];
      if (vid) { this.avVideos = items; this.photos = null; } else { this.photos = items.filter(f => isImg(f.name)); this.avVideos = null; }
      this.draw();
    }).catch(() => { $('#lb-list').innerHTML = '<div class="empty">Could not open this album</div>'; });
    return;
  }
  japi('/api/fs?path=' + enc(path)).then(r => { this.photos = (r.items || []).filter(f => !f.dir && isImg(f.name)); this.draw(); })
    .catch(() => { $('#lb-list').innerHTML = '<div class="empty">Could not open this album</div>'; });
};
P.library.viewer = function (i) {
  const ph = this.photos || []; if (!ph.length) return;
  i = (i + ph.length) % ph.length; const f = ph[i];
  sheet(`<div class="viewer"><img alt="" src="/api/fs/get?inline=1&path=${enc(f.path)}"><div class="row" style="margin-top:10px"><button class="btn icon" id="vw-p">&lsaquo;</button>
    <div class="m" style="flex:1;min-width:0"><div class="tt" style="overflow:hidden;text-overflow:ellipsis;white-space:nowrap">${esc(f.name)}</div><div class="st dim">${i + 1} / ${ph.length} &middot; ${fmtB(f.size)}</div></div>
    <a class="btn icon" href="/api/fs/get?path=${enc(f.path)}" download title="Download">${icon('down')}</a><button class="btn icon" id="vw-n">&rsaquo;</button><button class="btn icon ghost" data-close>${icon('x')}</button></div></div>`);
  $('#vw-p').onclick = () => this.viewer(i - 1); $('#vw-n').onclick = () => this.viewer(i + 1);
  document.onkeydown = e => { if ($('#sheet').hidden) { document.onkeydown = null; return; } if (e.key === 'ArrowLeft') this.viewer(i - 1); if (e.key === 'ArrowRight') this.viewer(i + 1); if (e.key === 'Escape') sheetClose(); };
};
const ST = {open: new Set(), last: '', retry: 0}; // v9.33: retry = timer of the 300 ms retry while the PS5 answers "pending"
const isOn = v => /^(on|si|sì|yes|attivo|1)$/i.test(String(v || '').trim());
P.settings = {
  title: 'Settings', icon: 'gear',
  render(v) {
    ST.last = '';
    v.innerHTML = `<p class="dim" style="margin-top:0">The same settings as on the PS5: changes apply at once on the console.</p><div id="st-root"><div class="skel"></div></div>`;
    v.onclick = e => {
      const b = e.target.closest('[data-set]'); if (!b) return;
      const [id, d] = b.dataset.set.split(':');
      wbCmd(d === 'act' ? 'act|' + id : 'set|' + id + '|' + d).then(() => setTimeout(() => this.poll(), 400));
    };
    v.addEventListener('toggle', e => { const s = e.target.closest && e.target.closest('details[data-sub]'); if (s) s.open ? ST.open.add(s.dataset.sub) : ST.open.delete(s.dataset.sub); }, true);
    this.poll();
  },
  poll() {
    wbGet('settings').then(d => {
      const el = $('#st-root'); if (!el) return;
      if (!d || d.pending || !d.sections) {
        el.innerHTML = '<div class="empty">Waiting for the PS5...</div>';
        if (d && d.pending) { clearTimeout(ST.retry); ST.retry = setTimeout(() => { if (ROUTE.name === 'settings') this.poll(); }, 300); } // v9.33
        return;
      }
      const sig = JSON.stringify(d); if (sig === ST.last) return; ST.last = sig; // redraw only when something changed
      const ctl = r => r.k === 'toggle' ? `<button class="sw ${isOn(r.v) ? 'on' : ''}" data-set="${r.id}:${r.t ? 'act' : (isOn(r.v) ? -1 : 1)}" aria-label="${esc(r.l)}"><i></i></button>`
        : r.k === 'action' ? `<button class="btn sm" data-set="${r.id}:act">Run on PS5</button>`
        : `<div class="stepper"><button class="btn icon sm" data-set="${r.id}:-1" aria-label="less">&lsaquo;</button><button class="btn icon sm" data-set="${r.id}:1" aria-label="more">&rsaquo;</button></div>`;
      const row = r => `<div class="item"><div class="m"><div class="tt">${esc(r.l)}</div>${r.v && r.k === 'value' ? `<div class="st acc-t">${esc(r.v)}</div>` : r.v && r.k === 'action' ? `<div class="st">${esc(r.v)}</div>` : ''}</div>${ctl(r)}</div>`;
      el.innerHTML = d.sections.map(s => `<div class="section-h">${esc(s.n)}</div><div class="card st-card"><div class="list">${s.rows.map(r => r.sub
        ? `<details class="sub" data-sub="${esc(s.n + '/' + r.sub)}"${ST.open.has(s.n + '/' + r.sub) ? ' open' : ''}><summary>${esc(r.sub)}<span class="n">${r.rows.length}</span></summary><div class="list">${r.rows.map(row).join('')}</div></details>`
        : row(r)).join('')}</div></div>`).join('');
    }).catch(() => {});
  }
};
/* ---------- v8.97: shop catalogs (every catalog of the console, managed from here) ---------- */
const SHOP = {secs: [], file: localStorage.getItem('shop.file') || '', q: '', items: [], total: 0, dir: ''};
const shopSec = () => SHOP.secs.find(s => s.file === SHOP.file) || SHOP.secs.find(s => s.count > 0) || SHOP.secs[0];
P.shop = {
  title: 'Shop', icon: 'bag',
  render(v) {
    v.innerHTML = '<div class="skel"></div>';
    japi('/api/v2/shop/list').then(r => { SHOP.secs = r.sections || []; SHOP.dir = r.dir || ''; this.page(v); })
      .catch(() => { v.innerHTML = '<div class="empty">The console did not answer</div>'; });
  },
  page(v) {
    const cur = shopSec();
    if (cur) SHOP.file = cur.file;
    v.innerHTML = `<div class="row" style="flex-wrap:wrap;margin-bottom:12px;gap:8px">
        <div class="seg tabs" id="sh-c">${SHOP.secs.map(s => `<button class="btn sm ${cur && s.file === cur.file ? 'acc' : ''}" data-f="${esc(s.file)}">${esc(s.name)} <span class="dim">${s.err ? '!' : s.count}</span></button>`).join('')}</div>
        <button class="btn sm" id="sh-man">${icon('gear')}Catalogs</button><button class="btn sm" id="sh-up">${icon('down')}Upload catalog</button></div>
      ${cur ? `<div class="row" style="margin-bottom:10px"><input class="input" id="sh-q" placeholder="Search ${esc(cur.name)}" style="flex:1" value="${esc(SHOP.q)}"></div>
      <div id="sh-n" class="dim" style="margin:0 0 10px"></div><div id="sh-g" class="sgrid"><div class="skel"></div></div>
      <div class="ctrls" style="justify-content:center"><button class="btn" id="sh-more" hidden>Load more</button></div>`
      : `<div class="card empty-card"><h2>${icon('bag')}No catalogs yet</h2><p class="dim">A catalog is a JSON list of games or files with their links (the same files the Shop on the PS5 uses). Add one from a web address or upload a file.</p><button class="btn acc" id="sh-man2">${icon('plus')}Add a catalog</button></div>`}`;
    $('#sh-man').onclick = () => this.manage(v);
    if (!cur) { $('#sh-man2').onclick = () => this.manage(v); return; }
    { const su = $('#sh-up'); if (su) su.onclick = () => uploadTo('catalogs', '.json', () => { toast('Catalog uploaded - reloading'); wbCmd('shopreload').catch(() => {}); setTimeout(() => this.render(v), 1500); }); } // v1.005 FIX: tell the app to rescan /catalogs (upload alone did not reload them)le rescans /data/ps_play/catalogs on open
    $('#sh-c').onclick = e => { const b = e.target.closest('[data-f]'); if (!b) return; SHOP.file = b.dataset.f; localStorage.setItem('shop.file', SHOP.file); SHOP.q = ''; this.page(v); };
    let t = 0; $('#sh-q').oninput = e => { clearTimeout(t); t = setTimeout(() => { SHOP.q = e.target.value.trim(); this.load(true); }, 350); };
    $('#sh-more').onclick = () => this.load(false);
    $('#sh-g').onclick = e => { const c = e.target.closest('[data-i]'); if (c) this.detail(SHOP.items[+c.dataset.i]); };
    this.load(true);
  },
  load(reset) {
    const cur = shopSec(); if (!cur) return;
    if (reset) SHOP.items = [];
    if (cur.err) { $('#sh-g').innerHTML = `<div class="empty">${esc(cur.file)}: ${esc(cur.err)}</div>`; $('#sh-n').textContent = ''; return; }
    japi(`/api/v2/shop/items?s=${cur.i}&from=${SHOP.items.length}&n=48${SHOP.q ? '&q=' + enc(SHOP.q) : ''}`).then(r => {
      SHOP.total = r.total || 0; SHOP.items = SHOP.items.concat(r.items || []); this.draw();
    }).catch(() => { const g = $('#sh-g'); if (g) g.innerHTML = '<div class="empty">The catalog is not available</div>'; });
  },
  draw() {
    const g = $('#sh-g'); if (!g) return;
    $('#sh-n').textContent = SHOP.total + (SHOP.total === 1 ? ' title' : ' titles');
    g.innerHTML = SHOP.items.map((it, i) => `<div class="scell" data-i="${i}"><div class="sp"><span>${esc((it.t || '?').slice(0, 1))}</span>${it.p ? `<img loading="lazy" alt="" src="${esc(it.p)}" onerror="this.style.display='none'">` : ''}</div>
      <div class="sn">${esc(it.t)}</div><div class="dim">${(it.lk || []).length} link${(it.lk || []).length === 1 ? '' : 's'}</div></div>`).join('') || '<div class="empty">Nothing found</div>';
    $('#sh-more').hidden = SHOP.items.length >= SHOP.total;
  },
  detail(it) {
    if (!it) return;
    const lk = it.lk || [];
    sheet(`<h3>${esc(it.t)}</h3>${it.p ? `<img src="${esc(it.p)}" alt="" class="sh-hero">` : ''}${it.d ? `<p class="dim" style="white-space:pre-wrap">${esc(it.d)}</p>` : ''}
      <div class="list" id="lk-list">${lk.map((l, k) => linkRow(l.n || 'Link', l.u, k)).join('')}</div>
      <button class="btn ghost" data-close style="margin-top:10px">Close</button>`);
    wireLinks($('#lk-list'), lk.map(l => l.u));
  },
  manage(v) {
    const rows = SHOP.secs.map(s => `<div class="item"><div class="m"><div class="tt">${esc(s.name)} ${s.usb ? '<span class="chip">USB</span>' : ''}</div>
      <div class="st">${esc(s.file)} &middot; ${s.err ? '<span class="err">' + esc(s.err) + '</span>' : s.count + ' titles'} &middot; ${fmtB(s.bytes)}</div></div>
      ${s.usb ? '' : `<button class="btn sm danger" data-del="${esc(s.file)}">${icon('trash')}</button>`}</div>`).join('') || '<div class="empty">No catalogs yet</div>';
    sheet(`<h3>${icon('bag')}Shop catalogs</h3>
      <div class="list">${rows}</div>
      <h4 style="margin:16px 0 8px">Add from a web address</h4>
      <input class="input" id="ca-url" placeholder="https://.../catalog.json" autocomplete="off" style="width:100%;box-sizing:border-box">
      <div class="row" style="margin-top:8px"><input class="input" id="ca-name" placeholder="Name (optional, e.g. PS4)" style="flex:1"><button class="btn acc" id="ca-add">${icon('plus')}Add</button></div>
      <p class="dim" style="margin:6px 0 0;font-size:13px">The console downloads it and checks it with the same reader as the Shop on the PS5. Name it ps5, ps4, ps3, ps2, ps1 or evox to file it under that section.</p>
      <h4 style="margin:16px 0 8px">Or upload a file</h4>
      <div class="row"><input type="file" id="ca-file" accept=".json,application/json" class="input" style="flex:1"><button class="btn" id="ca-up">${icon('up')}Upload</button></div>
      <div class="ctrls" style="margin-top:14px"><button class="btn" id="ca-rl">${icon('refresh')}Reload on the PS5</button><button class="btn ghost" data-close>Close</button></div>`);
    const back = () => { sheetClose(); this.render(v); };
    $('#sheet-box').onclick = e => {
      const d = e.target.closest('[data-del]'); if (!d) return;
      if (!confirm('Delete the catalog ' + d.dataset.del + ' from the console?')) return;
      jpost('/api/v2/shop/del', {file: d.dataset.del}).then(r => { toast(r.ok ? 'Catalog deleted' : 'Could not delete it', r.ok ? 'ok' : 'err'); back(); });
    };
    const add = replace => {
      const url = $('#ca-url').value.trim(), name = $('#ca-name').value.trim();
      if (!/^https?:\/\//i.test(url)) { toast('Paste an address starting with http:// or https://', 'err'); return; }
      const b = $('#ca-add'); b.disabled = true; b.textContent = 'Checking...';
      fetch('/api/v2/shop/add', {method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'}, body: 'url=' + enc(url) + '&name=' + enc(name) + (replace ? '&replace=1' : '')})
        .then(need_login).then(r => r.json().then(j => [r.status, j])).then(([st, j]) => {
          if (st === 409 && confirm('A catalog with this name is already on the console. Replace it?')) return add(true);
          if (j.ok) { toast(`Catalog added: ${j.count} titles`, 'ok'); back(); return; }
          if (st !== 409) toast(j.err || 'Could not add it', 'err');
        }).catch(() => toast('Could not add it', 'err')).finally(() => { const bb = $('#ca-add'); if (bb) { bb.disabled = false; bb.innerHTML = icon('plus') + 'Add'; } });
    };
    $('#ca-add').onclick = () => add(false);
    $('#ca-up').onclick = () => {
      const f = $('#ca-file').files[0]; if (!f) { toast('Choose a .json file first', 'err'); return; }
      const x = new XMLHttpRequest(); x.open('POST', '/upload/fs?dir=' + enc(SHOP.dir), true);
      x.setRequestHeader('X-Filename', encodeURIComponent(f.name)); x.setRequestHeader('X-Filename-Encoding', 'uri');
      x.onload = () => { post('/api/v2/shop/reload', {}); japi('/api/v2/shop/list').then(r => { const s = (r.sections || []).find(z => z.file === f.name);
        toast(s ? (s.err ? f.name + ': ' + s.err : `Catalog uploaded: ${s.count} titles`) : 'Uploaded', s && !s.err ? 'ok' : 'err'); back(); }); };
      x.onerror = () => toast('Upload failed', 'err');
      x.send(f);
    };
    $('#ca-rl').onclick = () => post('/api/v2/shop/reload', {}).then(() => toast('The Shop on the PS5 reloads its catalogs', 'ok'));
  }
};
/* a link with its actions: send to the PS5 (download, or play for media), find the direct link, copy */
function linkRow(name, u, k) {
  const media = kindOf(u) === 'media';
  return `<div class="item lk" data-k="${k}"><div class="m"><div class="tt">${esc(name)}</div><div class="st">${esc(u)}</div><div class="st lk-res"></div></div>
    <div class="ctrls" style="margin:0;flex-wrap:nowrap">${media ? `<button class="btn sm acc" data-a="play" title="Play on PS5">${icon('play')}</button>` : ''}
    <button class="btn sm ${media ? '' : 'acc'}" data-a="dl" title="Send to the PS5">${icon('down')}</button>
    ${/^https?:/i.test(u) ? `<button class="btn sm" data-a="res" title="Find the direct link">${icon('link')}</button>` : ''}
    <button class="btn sm ghost" data-a="copy" title="Copy">${icon('log')}</button></div></div>`;
}
function wireLinks(box, urls) {
  if (!box) return;
  box.onclick = e => {
    const b = e.target.closest('[data-a]'); const row = e.target.closest('[data-k]'); if (!b || !row) return;
    const u = row.dataset.direct || urls[+row.dataset.k];
    if (b.dataset.a === 'play') playOnPs5(u);
    else if (b.dataset.a === 'dl') sendLink(u);
    else if (b.dataset.a === 'copy') copyText(u);
    else if (b.dataset.a === 'res') {
      const out = $('.lk-res', row); out.textContent = 'Resolving on the PS5...';
      japi('/api/resolve?u=' + enc(urls[+row.dataset.k])).then(r => {
        if (r && r.direct) { row.dataset.direct = r.direct; out.innerHTML = '<span class="ok">Direct link:</span> ' + esc(r.direct); toast('Direct link found: the buttons now use it', 'ok'); }
        else out.textContent = 'No direct link found: the original one is used';
      }).catch(() => { out.textContent = 'Could not resolve it'; });
    }
  };
}
function copyText(t) {
  (navigator.clipboard && window.isSecureContext ? navigator.clipboard.writeText(t) : Promise.reject()).catch(() => {
    const a = document.createElement('textarea'); a.value = t; document.body.appendChild(a); a.select(); try { document.execCommand('copy'); } catch (e) {} a.remove();
  }).then(() => toast('Copied', 'ok'), () => toast('Copied', 'ok'));
}
/* ---------- v8.97: streaming (Stremio addons of the console: browse, details, sources, send to the PS5) ---------- */
const SX = {
  norm(u) { // what users paste: stremio://..., an addon page, a base URL -> the manifest URL
    u = (u || '').trim().replace(/^stremio:\/\//i, 'https://');
    if (!/^https?:\/\//i.test(u)) return '';
    if (/\/manifest\.json(\?.*)?$/i.test(u)) return u;
    return u.replace(/\/(configure)?\/?$/i, '') + '/manifest.json';
  },
  base(manifest) { return (manifest || '').replace(/\/manifest\.json(\?.*)?$/i, ''); },
  get(url) { // the browser first (addons allow CORS); through the console when it cannot (CORS, http on an https panel)
    return fetch(url).then(r => r.ok ? r.json() : Promise.reject(new Error('HTTP ' + r.status)))
      .catch(() => japi('/api/v2/fetch?u=' + enc(url)));
  },
  catUrl(base, type, id, extra) {
    const ex = Object.keys(extra || {}).filter(k => extra[k] !== undefined && extra[k] !== '' && extra[k] !== 0).map(k => k + '=' + encodeURIComponent(extra[k])).join('&');
    return `${base}/catalog/${type}/${id}${ex ? '/' + ex : ''}.json`;
  },
  magnet(s) {
    let m = 'magnet:?xt=urn:btih:' + s.infoHash;
    if (s.title || s.name) m += '&dn=' + encodeURIComponent((s.title || s.name).split('\n')[0]);
    (s.sources || []).forEach(x => { if (/^tracker:/.test(x)) m += '&tr=' + encodeURIComponent(x.slice(8)); });
    return m;
  },
  st: {tab: 'browse', addons: [], active: -1, cat: localStorage.getItem('sx.cat') || '', q: '', items: [], skip: 0, more: false, busy: false}
};
P.stream = {
  title: 'Streaming', icon: 'film',
  render(v) {
    v.innerHTML = `<div class="row" style="margin-bottom:12px"><div class="seg" id="sx-tab"><button class="btn sm" data-t="browse">${icon('grid')}Browse</button><button class="btn sm" data-t="addons">${icon('gear')}Addons</button></div></div><div id="sx-body"><div class="skel"></div></div>`;
    $('#sx-tab').onclick = e => { const b = e.target.closest('[data-t]'); if (!b) return; SX.st.tab = b.dataset.t; this.show(); };
    this.refresh().then(() => this.show());
  },
  refresh() { return wbGet('stremio').then(r => { if (r && r.addons) { SX.st.addons = r.addons; SX.st.active = r.active; } }).catch(() => {}); },
  poll() { if (SX.st.tab === 'addons') this.refresh().then(() => this.addons(true)); },
  show() {
    $$('#sx-tab [data-t]').forEach(b => b.classList.toggle('acc', b.dataset.t === SX.st.tab));
    if (SX.st.tab === 'addons') this.addons(); else this.browse();
  },
  cats() {
    const out = [];
    SX.st.addons.forEach((a, ai) => (a.cats || []).forEach(c => out.push({key: `${a.url}|${c.type}|${c.id}`, ai, a, c})));
    return out;
  },
  browse() {
    const b = $('#sx-body'); if (!b) return;
    const cats = this.cats();
    if (!SX.st.addons.length) { b.innerHTML = '<div class="empty">Loading the addons of the console...</div>'; setTimeout(() => this.refresh().then(() => SX.st.tab === 'browse' && this.browse()), 1500); return; }
    if (!cats.length) { b.innerHTML = `<div class="card"><h2>${icon('film')}No catalogs</h2><p class="dim">None of your addons has a catalog yet (they may still be loading). Add one in Addons - Cinemeta gives the popular movies and series.</p></div>`; return; }
    if (!cats.find(x => x.key === SX.st.cat)) SX.st.cat = cats[0].key;
    b.innerHTML = `<div class="row" style="flex-wrap:wrap;margin-bottom:10px;gap:8px"><select class="input" id="sx-cat" style="flex:1;min-width:200px">${cats.map(x => `<option value="${esc(x.key)}" ${x.key === SX.st.cat ? 'selected' : ''}>${esc((x.a.name || 'Addon') + ' - ' + (x.c.name || x.c.id) + ' (' + x.c.type + ')')}</option>`).join('')}</select>
      <input class="input" id="sx-q" placeholder="Search" style="flex:1;min-width:160px" value="${esc(SX.st.q)}"></div>
      <div id="sx-g" class="sgrid"><div class="skel"></div></div><div class="ctrls" style="justify-content:center"><button class="btn" id="sx-more" hidden>Load more</button></div>`;
    $('#sx-cat').onchange = e => { SX.st.cat = e.target.value; localStorage.setItem('sx.cat', SX.st.cat); this.load(true); };
    let t = 0; $('#sx-q').oninput = e => { clearTimeout(t); t = setTimeout(() => { SX.st.q = e.target.value.trim(); this.load(true); }, 450); };
    $('#sx-more').onclick = () => this.load(false);
    $('#sx-g').onclick = e => { const c = e.target.closest('[data-i]'); if (c) this.detail(SX.st.items[+c.dataset.i]); };
    this.load(true);
  },
  load(reset) {
    const x = this.cats().find(z => z.key === SX.st.cat); if (!x) return;
    if (reset) { SX.st.items = []; SX.st.skip = 0; }
    const g = $('#sx-g'); if (reset && g) g.innerHTML = '<div class="skel"></div>';
    const url = SX.catUrl(SX.base(x.a.url), x.c.type, x.c.id, SX.st.q ? {search: SX.st.q} : {skip: SX.st.skip});
    const want = SX.st.cat + '#' + SX.st.q + '#' + SX.st.skip;
    SX.get(url).then(r => {
      if (want !== SX.st.cat + '#' + SX.st.q + '#' + SX.st.skip) return; // the user moved on
      const metas = (r && r.metas) || [];
      SX.st.items = SX.st.items.concat(metas); SX.st.skip += metas.length; SX.st.more = !SX.st.q && metas.length > 0;
      this.draw();
    }).catch(() => { const gg = $('#sx-g'); if (gg) gg.innerHTML = `<div class="empty">${SX.st.q ? 'This catalog cannot search, or nothing was found' : 'This catalog did not answer'}</div>`; });
  },
  draw() {
    const g = $('#sx-g'); if (!g) return;
    g.innerHTML = SX.st.items.map((m, i) => `<div class="scell" data-i="${i}"><div class="sp"><span>${esc((m.name || '?').slice(0, 1))}</span>${m.poster ? `<img loading="lazy" alt="" src="${esc(m.poster)}" onerror="this.style.display='none'">` : ''}</div>
      <div class="sn">${esc(m.name || '')}</div><div class="dim">${esc([m.releaseInfo, m.imdbRating ? '\u2605 ' + m.imdbRating : ''].filter(Boolean).join(' \u00b7 '))}</div></div>`).join('') || '<div class="empty">Nothing here</div>';
    $('#sx-more').hidden = !SX.st.more;
  },
  detail(m) {
    if (!m) return;
    sheet(`<h3>${esc(m.name || '')}</h3><div id="sx-d"><div class="skel"></div></div><button class="btn ghost" data-close style="margin-top:10px">Close</button>`);
    const ma = SX.st.addons.find(a => a.meta && a.url.includes('cinemeta')) || SX.st.addons.find(a => a.meta) || null;
    const show = meta => {
      meta = meta || m;
      const d = $('#sx-d'); if (!d) return;
      const vids = (meta.videos || []).filter(x => x.id);
      const seasons = [...new Set(vids.map(x => x.season || 0))].sort((a, b) => (a || 99) - (b || 99));
      d.innerHTML = `${meta.background || meta.poster ? `<img src="${esc(meta.background || meta.poster)}" alt="" class="sh-hero">` : ''}
        <p class="dim">${esc([meta.releaseInfo || meta.year, (meta.genres || meta.genre || []).slice(0, 4).join(', '), meta.runtime, meta.imdbRating ? 'IMDb ' + meta.imdbRating : ''].filter(Boolean).join(' · '))}</p>
        ${meta.description ? `<p style="white-space:pre-wrap">${esc(meta.description)}</p>` : ''}
        ${m.type === 'series' && vids.length ? `<div class="row" style="margin:10px 0"><select class="input" id="sx-se">${seasons.map(s => `<option value="${s}">${s ? 'Season ' + s : 'Specials'}</option>`).join('')}</select></div><div class="list" id="sx-ep"></div>`
          : `<div class="ctrls"><button class="btn acc" id="sx-src">${icon('play')}Find sources</button></div>`}
        <div id="sx-s"></div>`;
      if ($('#sx-src')) $('#sx-src').onclick = () => this.sources(m.type, m.id, $('#sx-s'));
      const se = $('#sx-se');
      if (se) {
        const first = seasons.find(s => s > 0); if (first !== undefined) se.value = first;
        const eps = () => { const sn = +se.value; $('#sx-ep').innerHTML = vids.filter(x => (x.season || 0) === sn).sort((a, b) => (a.episode || 0) - (b.episode || 0))
          .map(x => `<div class="item" data-ep="${esc(x.id)}"><div class="m"><div class="tt">${x.episode ? x.episode + '. ' : ''}${esc(x.name || x.title || 'Episode')}</div><div class="st">${esc((x.released || '').slice(0, 10))}</div></div><button class="btn sm acc">${icon('play')}Sources</button></div>`).join(''); };
        se.onchange = eps; eps();
        $('#sx-ep').onclick = e => { const r = e.target.closest('[data-ep]'); if (r) this.sources('series', r.dataset.ep, $('#sx-s')); };
      }
    };
    if (ma) SX.get(`${SX.base(ma.url)}/meta/${m.type}/${m.id}.json`).then(r => show(r && r.meta)).catch(() => show(null)); else show(null);
  },
  sources(type, id, box) {
    const ads = SX.st.addons.filter(a => a.stream);
    if (!ads.length) { box.innerHTML = '<div class="empty">None of your addons gives sources: add one in Addons</div>'; return; }
    box.innerHTML = `<h4 style="margin:14px 0 6px">Sources</h4><div class="list" id="sx-sl"><div class="skel"></div></div>`;
    box.scrollIntoView({behavior: 'smooth', block: 'start'});
    const all = [];
    let pending = ads.length;
    const draw = () => {
      const l = $('#sx-sl'); if (!l) return;
      l.innerHTML = all.map((s, k) => {
        const u = s.url || (s.infoHash ? SX.magnet(s) : s.externalUrl || '');
        const lines = (s.title || s.description || '').split('\n').filter(Boolean);
        return `<div class="item lk" data-k="${k}"><div class="m"><div class="tt">${esc(lines[0] || s.name || 'Source')}</div><div class="st">${esc([s._addon, (s.name || '').replace(/\n/g, ' '), lines.slice(1).join(' · ')].filter(Boolean).join(' · '))}</div><div class="st lk-res"></div></div>
          <div class="ctrls" style="margin:0;flex-wrap:nowrap">${s.url ? `<button class="btn sm acc" data-a="play" title="Play on PS5">${icon('play')}</button><button class="btn sm" data-a="dl" title="Download on the PS5">${icon('down')}</button>`
            : s.infoHash ? `<button class="btn sm acc" data-a="dl" title="Add the torrent on the PS5">${icon('magnet')}</button>`
            : s.externalUrl ? `<a class="btn sm" href="${esc(s.externalUrl)}" target="_blank" rel="noopener">${icon('link')}</a>` : ''}
          ${u ? `<button class="btn sm ghost" data-a="copy" title="Copy">${icon('log')}</button>` : ''}</div></div>`;
      }).join('') || (pending ? '<div class="skel"></div>' : '<div class="empty">No sources found for this title</div>');
      wireLinks(l, all.map(s => s.url || (s.infoHash ? SX.magnet(s) : s.externalUrl || '')));
    };
    ads.forEach(a => SX.get(`${SX.base(a.url)}/stream/${type}/${id}.json`).then(r => { (r && r.streams || []).forEach(s => { s._addon = a.name || 'Addon'; all.push(s); }); })
      .catch(() => {}).finally(() => { pending--; draw(); }));
  },
  addons(quiet) {
    const b = $('#sx-body'); if (!b) return;
    if (quiet && b.contains(document.activeElement) && document.activeElement.tagName === 'INPUT') return; // do not redraw under the user's typing
    if (quiet && $('#sx-found') && $('#sx-found').children.length) return; // v10.02: keep the search results on screen
    const st = ['loading', 'ready', 'not reachable'];
    const caps = a => ['catalog', 'stream', 'subs', 'meta'].filter(k => a[k]).map(k => `<span class="chip">${{catalog: 'catalogs', stream: 'sources', subs: 'subtitles', meta: 'details'}[k]}</span>`).join(' ');
    b.innerHTML = `<div class="card"><h2>${icon('search')}Find addons</h2>
        <div class="row"><input class="input" id="sx-find" placeholder="Search the Stremio addon catalogue (e.g. subtitles, anime, torrent)" autocomplete="off" style="flex:1"><button class="btn" id="sx-findb">${icon('search')}Search</button></div>
        <div class="list" id="sx-found" style="margin-top:10px"></div></div>
      <div class="card"><h2>${icon('plus')}Add an addon</h2>
        <div class="row"><input class="input" id="sx-add" placeholder="Addon address (https://.../manifest.json or stremio://...)" autocomplete="off" style="flex:1"><button class="btn acc" id="sx-addb">Add</button></div>
        <p class="dim" style="margin:8px 0 0;font-size:13px">Quick add: <a href="#" data-q="https://v3-cinemeta.strem.io/manifest.json">Cinemeta</a> (movie and series catalogs) &middot; <a href="#" data-q="https://opensubtitles-v3.strem.io/manifest.json">OpenSubtitles</a> (subtitles)</p></div>
      <div class="list" style="margin-top:12px">${SX.st.addons.map((a, i) => `<div class="item ${i === SX.st.active ? 'on' : ''}" data-u="${esc(a.url)}"><div class="m"><div class="tt">${esc(a.name || a.url)} ${i === SX.st.active ? '<span class="chip on">active</span>' : ''}</div>
          <div class="st">${a.state === -1 ? '<span class="err">not reachable</span>' : st[a.state] || ''} ${caps(a)}</div><div class="st">${esc(a.url)}</div></div>
          <div class="ctrls" style="margin:0;flex-wrap:nowrap">${a.catalog && i !== SX.st.active ? '<button class="btn sm" data-a="active" title="Use for the PS5 Streaming page">Active</button>' : ''}
          <button class="btn sm ghost" data-a="up" title="Up">&#8593;</button><button class="btn sm ghost" data-a="down" title="Down">&#8595;</button><button class="btn sm danger" data-a="del" title="Remove">${icon('trash')}</button></div></div>`).join('') || '<div class="empty">No addons</div>'}</div>`;
    const send = (op, u) => wbCmd(`sx|${op}|${u}`).then(() => { toast(op === 'add' ? 'Addon added: it is loading' : 'Done', 'ok'); setTimeout(() => this.refresh().then(() => this.addons()), 700); });
    const add = u => { const m = SX.norm(u); if (!m) { toast('Paste an addon address (https:// or stremio://)', 'err'); return; } send('add', m); };
    $('#sx-addb').onclick = () => add($('#sx-add').value);
    const find = () => { const q = $('#sx-find').value.trim(); $('#sx-found').innerHTML = '<div class="skel"></div>';
      japi('/api/ms/addons?q=' + enc(q)).then(l => { $('#sx-found').innerHTML = l.map(a => `<div class="item">${a.logo ? `<img class="th" src="${esc(a.logo)}" alt="" style="width:40px;height:40px;border-radius:8px;object-fit:contain">` : ''}
        <div class="m"><div class="tt">${esc(a.name)}</div><div class="st">${esc(a.desc)}</div></div><button class="btn sm acc" data-q="${esc(a.url)}">${icon('plus')}Add</button></div>`).join('') || '<div class="empty">No addon found</div>'; })
        .catch(() => { $('#sx-found').innerHTML = '<div class="empty">The catalogue is not reachable</div>'; }); };
    $('#sx-findb').onclick = find;
    $('#sx-find').onkeydown = e => { if (e.key === 'Enter') find(); };
    $('#sx-add').onkeydown = e => { if (e.key === 'Enter') add(e.target.value); };
    b.onclick = e => {
      const q = e.target.closest('[data-q]'); if (q) { e.preventDefault(); add(q.dataset.q); return; }
      const a = e.target.closest('[data-a]'), row = e.target.closest('[data-u]'); if (!a || !row) return;
      if (a.dataset.a === 'del' && !confirm('Remove this addon from the console?')) return;
      send(a.dataset.a, row.dataset.u);
    };
  }
};
/* ---------- v8.96: JavaScript on the PS5 (Ladybird LibJS, js.elf) ---------- */
const JS_EX = {
  'Hello': "console.log('Hello from Ladybird on the PS5!');\nconsole.log('2 + 2 =', 2 + 2);",
  'Speed test': "const t = Date.now();\nconst fib = n => n < 2 ? n : fib(n - 1) + fib(n - 2);\nconsole.log('fib(25) =', fib(25), 'in', Date.now() - t, 'ms');",
  'Objects and JSON': "const games = [{t: 'Astro', y: 2024}, {t: 'Returnal', y: 2021}];\nconst m = new Map(games.map(g => [g.t, g.y]));\nconsole.log(JSON.stringify([...m]), [...new Set([3, 1, 3, 2])].sort());",
  'Async': "const wait = ms => new Promise(r => setTimeout(r, ms));\n(async () => { console.log('start'); await wait(300); console.log('after 300 ms'); })();",
  'Dates and text': "const d = new Date();\nconsole.log(d.toISOString());\nconsole.log('Città'.normalize('NFD').length, 'ÄÖÜ'.toLowerCase(), [...'héllo'].reverse().join(''));"
};
P.js = {
  title: 'JavaScript', icon: 'code',
  render(v) {
    let saved = '';
    try { saved = localStorage.getItem('pp_js') || ''; } catch (e) {}
    v.innerHTML = `<div class="card"><p class="dim" style="margin:0 0 12px">Runs on the PS5 with Ladybird's JavaScript engine (LibJS, interpreter). <code>console.log()</code> appears below.</p>
      <textarea class="input" id="js-code" rows="12" spellcheck="false" autocapitalize="off" style="width:100%;box-sizing:border-box;font:13px/1.5 ui-monospace,Menlo,Consolas,monospace;resize:vertical"></textarea>
      <div class="row" style="margin-top:10px;flex-wrap:wrap"><button class="btn acc" id="js-run">${icon('play')}Run on PS5</button>
      <select class="input" id="js-ex" style="flex:1;min-width:160px"><option value="">Examples...</option>${Object.keys(JS_EX).map(k => `<option>${esc(k)}</option>`).join('')}</select></div>
      <pre class="log" id="js-out">Output appears here.</pre></div>`;
    const ta = $('#js-code');
    ta.value = saved || JS_EX['Hello'];
    ta.oninput = () => { try { localStorage.setItem('pp_js', ta.value); } catch (e) {} };
    $('#js-ex').onchange = e => { if (JS_EX[e.target.value]) { ta.value = JS_EX[e.target.value]; ta.oninput(); } e.target.value = ''; };
    $('#js-run').onclick = () => {
      const b = $('#js-run'), o = $('#js-out');
      b.disabled = true; o.textContent = 'Running on the PS5...';
      fetch('/api/v2/js', {method: 'POST', headers: {'Content-Type': 'text/plain'}, body: ta.value}).then(need_login).then(r => r.json())
        .then(r => { o.textContent = r.ok ? ((r.out || '(no output)') + `\n-- ${r.ms} ms${r.timeout ? ' (still running after 20 s: the output may be partial)' : ''}`) : ('Error: ' + (r.err || '?')); })
        .catch(e => { o.textContent = 'Error: ' + e.message; })
        .finally(() => { b.disabled = false; });
    };
  }
};
/* ---------- v10.02: services, sections and the media site ---------- */
const SVC = {list: null, at: 0};
// v1.005 FIX: the grey skeleton box stayed forever because this fetch could hang with no response. Add an 8s timeout
// so the Promise always settles - the section then shows services or an empty-state, never the stuck grey placeholder.
const svcList = (force) => {
  if (!force && SVC.list && Date.now() - SVC.at < 15000) return Promise.resolve(SVC.list);
  const timeout = new Promise((_, rej) => setTimeout(() => rej(new Error('services timed out')), 8000));
  return Promise.race([japi('/api/ms/services'), timeout]).then(l => { SVC.list = l; SVC.at = Date.now(); return l; });
};
function svcCard(s) {
  return `<a class="scard" href="#/svc?kind=${enc(s.kind)}"><img src="${esc(s.icon)}" alt="" loading="lazy" onerror="this.style.visibility='hidden'">
    <div class="sn">${esc(s.name)}</div>${s.logged ? '' : '<span class="lock">Sign in</span>'}</a>`;
}
function svcSection(v, title, section, extra = '') {
  v.innerHTML = `${extra}<div class="sgrid" id="sg"><div class="skel"></div></div>`;
  svcList().then(l => { $('#sg').innerHTML = l.filter(s => !section || s.section === section).map(svcCard).join('') || '<p class="muted">Nothing here</p>'; })
    .catch(e => { $('#sg').innerHTML = `<p class="muted">${esc(e.message)}</p>`; });
}
P.home = {
  title: 'Home', icon: 'home',
  render(v) {
    v.innerHTML = '<div id="hm"><div class="skel"></div></div>';
    svcList(true).then(l => {
      const secs = [...new Set(l.map(s => s.section))];
      $('#hm').innerHTML = secs.map(sec => `<h2 class="sec">${esc(sec)}</h2><div class="sgrid">${l.filter(s => s.section === sec).map(svcCard).join('')}</div>`).join('');
    }).catch(e => { $('#hm').innerHTML = `<p class="muted">${esc(e.message)}</p>`; });
  }
};
P.streaming = {title: 'Streaming', icon: 'film', render(v) { svcSection(v, 'Streaming', 'Streaming', `<div class="card"><h2>${icon('play')}Stremio and IPTV</h2><div class="ctrls"><a class="btn" href="#/stream">Stremio</a><a class="btn" href="#/iptv">IPTV</a><a class="btn" href="#/cast">Send a link</a></div></div>`); }};
P.cgaming = {title: 'Cloud gaming', icon: 'pad', render(v) { svcSection(v, 'Cloud gaming', 'Cloud gaming'); }};
P.books = {title: 'Books', icon: 'file', render(v) { svcSection(v, 'Books', 'Books'); }};
P.music = {title: 'Music', icon: 'music', render(v) { svcSection(v, 'Music', 'Music', `<div class="card"><h2>${icon('music')}On the console</h2><div class="ctrls"><a class="btn" href="#/library?k=music">Music on the console and USB</a></div></div>`); }};
P.gallery = {title: 'Gallery', icon: 'image', render(v) { svcSection(v, 'Gallery', 'Photos', `<div class="card"><h2>${icon('image')}On the console</h2><div class="ctrls"><a class="btn" href="#/library?k=photos">Albums on the console and USB</a></div></div>`); }};
P.cloud = {title: 'Cloud storage', icon: 'folder', render(v) { svcSection(v, 'Cloud', 'Cloud'); }};
P.network = {title: 'Home network', icon: 'cast', render(v) { svcSection(v, 'Home network', 'Home network'); svcList().then(l => { $('#sg').innerHTML += l.filter(s => s.section === 'Downloads').map(svcCard).join(''); }); }};

/* the browser of one service: login form, logout, grid sections, search, items -> play on the console / here / download */
P.svc = {
  title: 'Service', icon: 'grid',
  render(v, q) {
    if (!SVC.list) { v.innerHTML = '<div class="skel"></div>'; svcList().then(() => P.svc.render(v, q)).catch(() => { SVC.list = []; P.svc.render(v, q); }); return; }
    const kind = q.get('kind') || '', node = q.get('node') || '';
    const S = (SVC.list || []).find(s => s.kind === kind) || {kind, name: kind, auth: 0};
    $('#title').textContent = S.name;
    v.innerHTML = `<div class="svh"><img src="${esc(S.icon || '')}" alt="" onerror="this.remove()"><b>${esc(S.name)}</b><span class="sp"></span>
      ${node ? `<button class="btn sm" onclick="history.back()">${icon('back10')}Back</button>` : ''}
      ${S.auth ? `<button class="btn sm danger" id="lo">${icon('x')}Log out</button>` : ''}</div><div id="sv"><div class="skel"></div></div>`;
    if ($('#lo')) $('#lo').onclick = () => { if (confirm('Log out of ' + S.name + '?')) jpost('/api/ms/logout', {kind}).then(() => { SVC.list = null; toast('Logged out'); P.svc.render(v, q); }); };
    japi('/api/ms/list?kind=' + enc(kind) + '&node=' + enc(node)).then(r => {
      if (r.login) return P.svc.form(S, v, q);
      if (!r.ok && !(r.items || []).length) { $('#sv').innerHTML = `<p class="muted">${esc(r.error || 'Nothing here')}</p>`; return; }
      P.svc.show(S, r.items || [], node);
    }).catch(e => { $('#sv').innerHTML = `<p class="muted">${esc(e.message)}</p>`; });
  },
  form(S, v, q) {
    const api = S.auth === 2;
    $('#sv').innerHTML = `<div class="card login"><h2>${icon('gear')}Sign in to ${esc(S.name)}</h2>
      <label>Server address (with the port)</label><input class="input" id="l-url" placeholder="192.168.1.10:8096" autocapitalize="none">
      ${api ? '' : '<label>Username</label><input class="input" id="l-user" autocapitalize="none" autocomplete="username">'}
      <label>${api ? 'API key' : 'Password'}</label><input class="input" id="l-pass" type="password" autocomplete="current-password">
      <div class="ctrls"><button class="btn acc" id="l-go">Sign in</button></div><p class="muted" id="l-msg"></p></div>`;
    $('#l-go').onclick = () => {
      $('#l-msg').textContent = 'Signing in...';
      jpost('/api/ms/login', {kind: S.kind, url: $('#l-url').value.trim(), user: $('#l-user') ? $('#l-user').value.trim() : '', pass: $('#l-pass').value})
        .then(r => { if (r.ok) { SVC.list = null; toast('Signed in'); P.svc.render(v, q); } else $('#l-msg').textContent = r.error || 'Sign-in failed'; });
    };
  },
  show(S, items, node) {
    const go = (n, t) => { location.hash = '#/svc?kind=' + enc(S.kind) + '&node=' + enc(n) + '&t=' + enc(t || ''); };
    const menu = items.filter(m => !m.section), secs = [...new Set(items.filter(m => m.section).map(m => m.section))];
    let h = '';
    const auth = items.find(m => m.type === 'AuthLink');
    if (auth) h += `<div class="card"><h2>${icon('link')}${esc(auth.title)}</h2><p>${esc((auth.overview || '').split('\n')[0])}</p><a class="btn acc" href="${esc(auth.auth)}" target="_blank" rel="noopener">Open the sign-in page</a></div>`;
    const rows = menu.filter(m => m.type !== 'AuthLink');
    if (rows.length) h += `<div class="list svl">${rows.map((m, i) => `<a class="item" data-i="${items.indexOf(m)}">${m.image ? `<img class="th" src="${esc(m.image)}" loading="lazy" alt="">` : icon(m.id.endsWith(':search') ? 'search' : m.folder ? 'folder' : 'play')}
      <div class="m"><div class="tt">${esc(m.title)}</div>${m.sub ? `<div class="st">${esc(m.sub)}</div>` : ''}</div></a>`).join('')}</div>`;
    if (secs.length) {
      h += `<div class="chips" id="chips">${secs.map((s, i) => `<button class="chip${i ? '' : ' on'}" data-s="${esc(s)}">${esc(s)}</button>`).join('')}</div><div class="pgrid" id="pg"></div>`;
    }
    $('#sv').innerHTML = h || '<p class="muted">Nothing here</p>';
    const grid = sec => {
      $('#pg').innerHTML = items.map((m, i) => [m, i]).filter(([m]) => m.section === sec).map(([m, i]) => `<a class="poster" data-i="${i}">
        <div class="pi">${m.image ? `<img src="${esc(m.image)}" loading="lazy" alt="">` : `<span>${esc((m.title || '?')[0])}</span>`}${m.type === 'Live' ? '<b class="live">LIVE</b>' : ''}</div>
        <div class="pt">${esc(m.title)}</div>${m.year || m.sub ? `<div class="ps">${esc(m.year || m.sub)}</div>` : ''}</a>`).join('');
    };
    if (secs.length) { grid(secs[0]); $('#chips').onclick = e => { const b = e.target.closest('.chip'); if (!b) return; $$('.chip').forEach(x => x.classList.toggle('on', x === b)); grid(b.dataset.s); }; }
    $('#sv').addEventListener('click', e => {
      const a = e.target.closest('[data-i]'); if (!a) return;
      const m = items[+a.dataset.i];
      if (m.id.endsWith(':search')) { const t = prompt(m.title); if (t) go(m.id.slice(0, -7) + ':q:' + t, t); return; }
      if (m.folder && m.id) { go(m.id, m.title); return; }
      P.svc.item(S, m);
    });
  },
  item(S, m) {
    sheet(`<h3>${esc(m.title)}</h3>${m.image ? `<img class="shimg" src="${esc(m.image)}" alt="">` : ''}${m.overview ? `<p class="muted">${esc(m.overview)}</p>` : ''}
      <div class="ctrls"><button class="btn acc" id="it-tv">${icon('play')}Play on the console</button><button class="btn" id="it-here">${icon('play')}Play here</button>
      <button class="btn" id="it-dl">${icon('down')}Download to the console</button></div><p class="muted" id="it-msg"></p>`);
    $('#it-tv').onclick = () => jpost('/api/ms/play', {kind: S.kind, name: S.name, id: m.id, title: m.title, play: m.play, type: m.type, image: m.image, folder: m.folder ? 1 : 0})
      .then(() => { toast('Sent to the console'); sheetClose(); });
    const resolve = () => { $('#it-msg').textContent = 'Getting the link...'; return japi('/api/ms/resolve?play=' + enc(m.play)).then(r => { if (!r.url) throw new Error(r.error || 'not available'); $('#it-msg').textContent = ''; return r.url; }); };
    $('#it-here').onclick = () => resolve().then(u => window.open(u, '_blank')).catch(e => { $('#it-msg').textContent = e.message; });
    $('#it-dl').onclick = () => resolve().then(u => post('/api/downloads', {url: u})).then(() => { toast('Download started on the console'); sheetClose(); }).catch(e => { $('#it-msg').textContent = e.message; });
  }
};

/* Recent, by kind (the console's own history) */
const recKind = r => r.path.startsWith('youtube:') || r.type === 'youtube' ? 'YouTube' : r.type === 'stream' ? 'Stremio' : r.type === 'iptv' ? 'TV'
  : r.type === 'photos' ? 'Gallery' : r.type === 'emu' ? 'Games' : ['audio', 'subsonic', 'podcast', 'abs', 'radio', 'ytmusic'].includes(r.type) ? 'Music'
  : r.type === 'video' ? (r.path.startsWith('http') ? 'Online video' : 'Video') : (r.type || 'Other').replace(/^./, c => c.toUpperCase());
P.recent = {
  title: 'Recent', icon: 'refresh',
  render(v) {
    v.innerHTML = '<div class="chips" id="rc"></div><div class="list" id="rl"><div class="skel"></div></div>';
    japi('/api/ms/recent').then(all => {
      const kinds = ['All', ...new Set(all.map(recKind))];
      const show = k => { $('#rl').innerHTML = all.filter(r => k === 'All' || recKind(r) === k).map(r => `<div class="item"><div class="m"><div class="tt">${esc(r.name)}</div><div class="st">${esc(recKind(r))} · ${esc(r.path)}</div></div>
        ${r.path.startsWith('http') || r.path.startsWith('/') ? `<button class="btn sm" data-p="${esc(r.path)}">${icon('play')}On the console</button>` : ''}</div>`).join('') || '<p class="muted">Nothing here</p>'; };
      $('#rc').innerHTML = kinds.map((k, i) => `<button class="chip${i ? '' : ' on'}" data-k="${esc(k)}">${esc(k)}</button>`).join('');
      $('#rc').onclick = e => { const b = e.target.closest('.chip'); if (!b) return; $$('#rc .chip').forEach(x => x.classList.toggle('on', x === b)); show(b.dataset.k); };
      $('#rl').onclick = e => { const b = e.target.closest('[data-p]'); if (b) playOnPs5(b.dataset.p); };
      show('All');
    }).catch(e => { $('#rl').innerHTML = `<p class="muted">${esc(e.message)}</p>`; });
  }
};
P.dlnaw = {title: 'DLNA', icon: 'cast', render(v) { location.hash = '#/svc?kind=dlna'; }};

/* Emulators: the consoles and their games; a game starts on the console */
const EMU_NAMES = {gb: 'Game Boy / Color', nes: 'NES', md: 'Mega Drive', sms: 'Master System', gg: 'Game Gear', a7800: 'Atari 7800', psx: 'PlayStation', ps2: 'PlayStation 2', snes: 'SNES', gba: 'Game Boy Advance'};
P.emus = {
  title: 'Emulators', icon: 'pad',
  render(v) {
    v.innerHTML = `<div class="card"><h2>${icon('bag')}Add games</h2><p class="muted">Upload ROMs into /data/ps_play/roms/&lt;console&gt; with the File manager, or use the Homebrew Shop on the console (Emulators, R1).</p>
      <div class="ctrls"><a class="btn" href="#/files" onclick="FS.path='/data/ps_play/roms';localStorage.setItem('fs.path',FS.path)">${icon('folder')}Open the ROM folder</a><a class="btn acc" href="#/emupad">${icon('pad')}Touch pad</a></div></div><div id="em"><div class="skel"></div></div>`;
    japi('/api/ms/emus').then(sys => {
      $('#em').innerHTML = sys.filter(s => s.games.length).map(s => `<h2 class="sec">${esc(EMU_NAMES[s.sys] || s.sys)} <small>${s.games.length}</small></h2>
        <div class="list">${s.games.map(g => `<div class="item"><div class="m"><div class="tt">${esc(g.name)}</div><div class="st">${fmtB(g.size)}</div></div>
        <button class="btn sm acc" data-r="${esc(g.path)}">${icon('play')}Play on the console</button></div>`).join('')}</div>`).join('') || '<p class="muted">No games yet</p>';
      $('#em').onclick = e => { const b = e.target.closest('[data-r]'); if (b) jpost('/api/ms/play', {kind: 'emu', play: b.dataset.r, title: b.dataset.r.split('/').pop()}).then(() => { toast('Starting on the console'); location.hash = '#/emupad'; }); };
    }).catch(e => { $('#em').innerHTML = `<p class="muted">${esc(e.message)}</p>`; });
  }
};

/* v10.02: touch pad for the console's emulator games (held buttons and a stick), layout configurable and saved here */
const TPAD_BITS = {up: 0x10, down: 0x40, left: 0x80, right: 0x20, cross: 0x4000, circle: 0x2000, square: 0x8000, triangle: 0x1000,
  options: 0x0008, l1: 0x0400, r1: 0x0800, l2: 0x0100, r2: 0x0200};
const TPAD_LBL = {cross: '✕', circle: '○', square: '□', triangle: '△', options: 'START', l1: 'L1', r1: 'R1', l2: 'L2', r2: 'R2'};
P.emupad = {
  title: 'Touch pad', icon: 'pad',
  cfg() { const d = {size: 1, opacity: 0.85, swap: false, shoulders: true, stick: false, screen: true}; try { return Object.assign(d, JSON.parse(localStorage.getItem('tpad') || '{}')); } catch (e) { return d; } },
  render(v) {
    const c = this.cfg();
    const face = ['triangle', 'square', 'circle', 'cross'];
    v.innerHTML = `<div class="tpad-cfg card"><h2>${icon('gear')}Touch pad</h2><p class="muted">Start a game on the console (Emulators page or the PS5), then play with these buttons. The picture stays on the TV.</p>
      <div class="row" style="gap:14px;flex-wrap:wrap"><label>Size <input type="range" id="tp-size" min="0.7" max="1.5" step="0.05" value="${c.size}"></label>
      <label>Opacity <input type="range" id="tp-op" min="0.3" max="1" step="0.05" value="${c.opacity}"></label>
      <label><input type="checkbox" id="tp-swap" ${c.swap ? 'checked' : ''}> Buttons on the left</label>
      <label><input type="checkbox" id="tp-sh" ${c.shoulders ? 'checked' : ''}> L1/R1/L2/R2</label>
      <label><input type="checkbox" id="tp-st" ${c.stick ? 'checked' : ''}> Stick instead of the D-pad</label>
      <label><input type="checkbox" id="tp-scr" ${c.screen ? 'checked' : ''}> Show the game here</label></div></div>
      ${c.screen ? '<div class="tscreen"><canvas id="tp-cv" width="160" height="144"></canvas><div class="muted" id="tp-cvn">Waiting for a game on the console...</div></div>' : ''}
      <div class="gpad${c.swap ? ' swap' : ''}" id="tp" style="--s:${c.size};opacity:${c.opacity}">
        ${c.shoulders ? `<div class="tsh l"><b data-b="l2">L2</b><b data-b="l1">L1</b></div><div class="tsh r"><b data-b="r2">R2</b><b data-b="r1">R1</b></div>` : ''}
        ${c.stick ? '<div class="tstick" id="tp-stk"><i></i></div>' : `<div class="tdpad">${['up', 'left', 'right', 'down'].map(d => `<b class="${d}" data-b="${d}"></b>`).join('')}</div>`}
        <div class="tmid"><b data-b="options">START</b></div>
        <div class="tface">${face.map(f => `<b class="${f}" data-b="${f}">${TPAD_LBL[f]}</b>`).join('')}</div></div>`;
    const save = () => { this.leave(true); localStorage.setItem('tpad', JSON.stringify({size: +$('#tp-size').value, opacity: +$('#tp-op').value, swap: $('#tp-swap').checked, shoulders: $('#tp-sh').checked, stick: $('#tp-st').checked, screen: $('#tp-scr').checked})); this.render(v); };
    ['#tp-size', '#tp-op', '#tp-swap', '#tp-sh', '#tp-st', '#tp-scr'].forEach(id => { $(id).onchange = save; });
    // the game's picture (RGB565 from /api/emu/frame), refreshed as fast as the network allows (~10-20 fps on Wi-Fi). No sound.
    const cv = $('#tp-cv');
    if (cv) {
      const ctx = cv.getContext('2d'); let img = null; this._run = true;
      const loop = () => { if (!this._run) return;
        let idle = false;
        fetch('/api/emu/frame', {cache: 'no-store'}).then(r => { idle = r.status !== 200; return r.status === 200 ? r.arrayBuffer() : null; }).then(buf => {
          if (buf && buf.byteLength > 8) {
            const d = new DataView(buf), w = d.getUint16(4, true), h = d.getUint16(6, true);
            if (cv.width !== w || cv.height !== h || !img) { cv.width = w; cv.height = h; img = ctx.createImageData(w, h); }
            const px = img.data; let o = 0;
            for (let i = 8; i + 1 < buf.byteLength && o < px.length; i += 2) { const p = d.getUint16(i, true);
              px[o++] = ((p >> 11) & 31) * 255 / 31; px[o++] = ((p >> 5) & 63) * 255 / 63; px[o++] = (p & 31) * 255 / 31; px[o++] = 255; }
            ctx.putImageData(img, 0, 0); const n = $('#tp-cvn'); if (n) n.remove();
          }
        }).catch(() => { idle = true; }).finally(() => setTimeout(loop, document.hidden ? 2000 : idle ? 1000 : 66)); // v10.02: no game -> 1 s
      };
      loop();
    }
    let mask = 0, lx = 128, ly = 128, last = '';
    const send = () => { const k = mask + '|' + lx + '|' + ly; if (k === last) return; last = k;
      fetch('/api/pad?mask=' + mask.toString(16) + '&lx=' + lx.toString(16) + '&ly=' + ly.toString(16)).catch(() => {}); };
    const touches = new Map();
    const pad = $('#tp');
    const recompute = () => { mask = 0; touches.forEach(b => { if (b && TPAD_BITS[b]) mask |= TPAD_BITS[b]; }); send(); };
    const hit = (x, y) => { const el = document.elementFromPoint(x, y); const b = el && el.closest('[data-b]'); return b && pad.contains(b) ? b.dataset.b : null; };
    const onT = e => { e.preventDefault(); for (const t of e.changedTouches) { if (e.type === 'touchend' || e.type === 'touchcancel') touches.delete(t.identifier); else touches.set(t.identifier, hit(t.clientX, t.clientY)); }
      $$('[data-b]', pad).forEach(b => b.classList.toggle('on', [...touches.values()].includes(b.dataset.b))); recompute(); };
    ['touchstart', 'touchmove', 'touchend', 'touchcancel'].forEach(ev => pad.addEventListener(ev, onT, {passive: false}));
    pad.addEventListener('mousedown', e => { touches.set('m', hit(e.clientX, e.clientY)); recompute(); });
    window.addEventListener('mouseup', this._mu = () => { touches.delete('m'); recompute(); });
    const stk = $('#tp-stk');
    if (stk) {
      const knob = $('i', stk);
      const mv = e => { e.preventDefault(); const t = e.touches ? e.touches[0] : e; if (!t) return; const r = stk.getBoundingClientRect();
        let dx = (t.clientX - r.left - r.width / 2) / (r.width / 2), dy = (t.clientY - r.top - r.height / 2) / (r.height / 2); const m = Math.hypot(dx, dy); if (m > 1) { dx /= m; dy /= m; }
        knob.style.transform = `translate(${dx * 40}px,${dy * 40}px)`; lx = Math.round(128 + dx * 127); ly = Math.round(128 + dy * 127); send(); };
      const up = () => { knob.style.transform = ''; lx = ly = 128; send(); };
      stk.addEventListener('touchstart', mv, {passive: false}); stk.addEventListener('touchmove', mv, {passive: false}); stk.addEventListener('touchend', up); stk.addEventListener('touchcancel', up);
    }
    this._ka = setInterval(() => { last = ''; send(); }, 400); // keep-alive: the console always has the current state
    this._vis = () => { if (document.hidden) { touches.clear(); recompute(); } }; document.addEventListener('visibilitychange', this._vis);
  },
  leave(redraw) { this._run = false; clearInterval(this._ka); window.removeEventListener('mouseup', this._mu); document.removeEventListener('visibilitychange', this._vis); if (!redraw) fetch('/api/pad?mask=0&lx=80&ly=80').catch(() => {}); }
};

/* ---------- navigation ---------- */
// v10.02: the media site - Home (every service), then one entry per app tile
const NAV = ['home', 'streaming', 'shop', 'cgaming', 'books', 'files', 'gallery', 'music', 'downloads', 'recent', 'dlnaw', 'emus', 'emupad', 'cloud', 'network', 'settings', 'dash', 'remote', 'stream', 'iptv', 'cast', 'library', 'news', 'js', 'logs'];
const ROUTE = {name: '', page: null, timer: 0};
function buildNav() {
  $('#nav').innerHTML = NAV.map((n, i) => (n === 'settings' || n === 'dash' ? '<div class="sep"></div>' : '') + `<a href="#/${n}" data-r="${n}" title="${P[n].title}">${icon(P[n].icon)}<span>${P[n].title}</span></a>`).join('');
}
function route() {
  let h = location.hash.replace(/^#\/?/, '') || 'home';
  if (h.startsWith('fs=')) { FS.path = decodeURIComponent(h.slice(3)); localStorage.setItem('fs.path', FS.path); h = 'files'; } // v9.16: QR deep links
  else if (h === 'dl') h = 'downloads'; // v9.16
  const [name0, qs] = h.split('?'); const name = name0 === 'send' ? 'cast' : (P[name0] ? name0 : 'home');
  if (ROUTE.page && ROUTE.page.leave) ROUTE.page.leave();
  clearInterval(ROUTE.timer);
  ROUTE.name = name; ROUTE.page = P[name];
  $$('[data-r]').forEach(a => a.classList.toggle('on', a.dataset.r === name));
  $('#title').textContent = P[name].title; document.title = P[name].title + ' - PS Play';
  const v = $('#view'); v.onclick = null; P[name].render(v, new URLSearchParams(qs || ''));
  if (P[name].poll) ROUTE.timer = setInterval(() => { if (!document.hidden) P[name].poll(); }, 2000);
  sheetClose(); window.scrollTo(0, 0);
}
(() => { // v8.78: "Share > PS Play" from a phone (PWA share target) lands on /?url=... or /?text=...
  const sp = new URLSearchParams(location.search);
  const shared = sp.get('url') || ((sp.get('text') || '').match(/(https?:\/\/\S+|magnet:\S+)/) || [])[0];
  if (shared) history.replaceState(null, '', '/#/send?url=' + enc(shared));
})();
buildNav();
// v1.005: the 3-line menu button. On a wide screen it collapses/expands the sidebar (remembered); on a narrow screen
// it opens the sidebar as a drawer (side sheet) over a scrim, closed by the scrim, by picking an item, or by Escape.
(function () {
  const app = document.getElementById('app');
  const sideBtn = document.getElementById('side-toggle');     // the one inside the sidebar (desktop collapse)
  const menuBtn = document.getElementById('menu-btn');        // the header hamburger (always visible)
  const scrim = document.getElementById('side-scrim');
  const isMobile = () => window.matchMedia('(max-width:900px)').matches;
  let collapsed = false;
  try { collapsed = localStorage.getItem('pp_side') === '1'; } catch (e) {}
  const applyCollapse = () => app.classList.toggle('side-collapsed', collapsed);
  applyCollapse();
  const openDrawer = () => app.classList.add('side-open');
  const closeDrawer = () => app.classList.remove('side-open');
  const toggle = () => {
    if (isMobile()) { app.classList.contains('side-open') ? closeDrawer() : openDrawer(); }
    else { collapsed = !collapsed; applyCollapse(); try { localStorage.setItem('pp_side', collapsed ? '1' : '0'); } catch (e) {} }
  };
  if (menuBtn) menuBtn.onclick = toggle;
  if (sideBtn) sideBtn.onclick = toggle;
  if (scrim) scrim.onclick = closeDrawer;
  document.addEventListener('keydown', e => { if (e.key === 'Escape') closeDrawer(); });
  // picking a destination in the drawer closes it
  const nav = document.getElementById('nav');
  if (nav) nav.addEventListener('click', e => { if (e.target.closest('a') && isMobile()) closeDrawer(); });
  window.addEventListener('resize', () => { if (!isMobile()) closeDrawer(); });
})();
window.addEventListener('hashchange', route); route();
statusTick(); setInterval(() => { if (!document.hidden) statusTick(); }, 2000);
