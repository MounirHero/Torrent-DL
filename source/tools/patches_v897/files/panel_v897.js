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
        <button class="btn sm" id="sh-man">${icon('gear')}Catalogs</button></div>
      ${cur ? `<div class="row" style="margin-bottom:10px"><input class="input" id="sh-q" placeholder="Search ${esc(cur.name)}" style="flex:1" value="${esc(SHOP.q)}"></div>
      <div id="sh-n" class="dim" style="margin:0 0 10px"></div><div id="sh-g" class="sgrid"><div class="skel"></div></div>
      <div class="ctrls" style="justify-content:center"><button class="btn" id="sh-more" hidden>Load more</button></div>`
      : `<div class="card empty-card"><h2>${icon('bag')}No catalogs yet</h2><p class="dim">A catalog is a JSON list of games or files with their links (the same files the Shop on the PS5 uses). Add one from a web address or upload a file.</p><button class="btn acc" id="sh-man2">${icon('plus')}Add a catalog</button></div>`}`;
    $('#sh-man').onclick = () => this.manage(v);
    if (!cur) { $('#sh-man2').onclick = () => this.manage(v); return; }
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
    const st = ['loading', 'ready', 'not reachable'];
    const caps = a => ['catalog', 'stream', 'subs', 'meta'].filter(k => a[k]).map(k => `<span class="chip">${{catalog: 'catalogs', stream: 'sources', subs: 'subtitles', meta: 'details'}[k]}</span>`).join(' ');
    b.innerHTML = `<div class="card"><h2>${icon('plus')}Add an addon</h2>
        <div class="row"><input class="input" id="sx-add" placeholder="Addon address (https://.../manifest.json or stremio://...)" autocomplete="off" style="flex:1"><button class="btn acc" id="sx-addb">Add</button></div>
        <p class="dim" style="margin:8px 0 0;font-size:13px">Quick add: <a href="#" data-q="https://v3-cinemeta.strem.io/manifest.json">Cinemeta</a> (movie and series catalogs) &middot; <a href="#" data-q="https://opensubtitles-v3.strem.io/manifest.json">OpenSubtitles</a> (subtitles)</p></div>
      <div class="list" style="margin-top:12px">${SX.st.addons.map((a, i) => `<div class="item ${i === SX.st.active ? 'on' : ''}" data-u="${esc(a.url)}"><div class="m"><div class="tt">${esc(a.name || a.url)} ${i === SX.st.active ? '<span class="chip on">active</span>' : ''}</div>
          <div class="st">${a.state === -1 ? '<span class="err">not reachable</span>' : st[a.state] || ''} ${caps(a)}</div><div class="st">${esc(a.url)}</div></div>
          <div class="ctrls" style="margin:0;flex-wrap:nowrap">${a.catalog && i !== SX.st.active ? '<button class="btn sm" data-a="active" title="Use for the PS5 Streaming page">Active</button>' : ''}
          <button class="btn sm ghost" data-a="up" title="Up">&#8593;</button><button class="btn sm ghost" data-a="down" title="Down">&#8595;</button><button class="btn sm danger" data-a="del" title="Remove">${icon('trash')}</button></div></div>`).join('') || '<div class="empty">No addons</div>'}</div>`;
    const send = (op, u) => wbCmd(`sx|${op}|${u}`).then(() => { toast(op === 'add' ? 'Addon added: it is loading' : 'Done', 'ok'); setTimeout(() => this.refresh().then(() => this.addons()), 700); });
    const add = u => { const m = SX.norm(u); if (!m) { toast('Paste an addon address (https:// or stremio://)', 'err'); return; } send('add', m); };
    $('#sx-addb').onclick = () => add($('#sx-add').value);
    $('#sx-add').onkeydown = e => { if (e.key === 'Enter') add(e.target.value); };
    b.onclick = e => {
      const q = e.target.closest('[data-q]'); if (q) { e.preventDefault(); add(q.dataset.q); return; }
      const a = e.target.closest('[data-a]'), row = e.target.closest('[data-u]'); if (!a || !row) return;
      if (a.dataset.a === 'del' && !confirm('Remove this addon from the console?')) return;
      send(a.dataset.a, row.dataset.u);
    };
  }
};
