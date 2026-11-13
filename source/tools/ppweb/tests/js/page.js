const html = `<!doctype html><html><head><title>Test</title><script src="/lib.js"></script></head><body>
<form id="f" action="/search"><input id="q" name="q" placeholder="Search"><button type="submit">Go</button></form>
<div id="app"></div><a id="lnk" href="/next?x=1">next</a><a id="spa" href="/spa/page2">spa</a>
<script>
  // a small "framework": build the UI with the DOM API, route with pushState, data with fetch
  const app = document.getElementById('app');
  function render(items) { app.innerHTML = ''; const ul = document.createElement('ul'); for (const it of items) { const li = document.createElement('li'); li.className = 'it'; li.textContent = it; ul.appendChild(li); } app.appendChild(ul); }
  render(['loading']);
  fetch('/api/items', { method: 'POST', body: JSON.stringify({ n: 3 }) }).then(r => r.json()).then(j => render(['fetched ' + j.method, 'url ' + new URL(j.url).pathname]));
  document.getElementById('spa').addEventListener('click', (e) => { e.preventDefault(); history.pushState({ p: 2 }, '', e.currentTarget.getAttribute('href')); render(['page 2 by pushState', location.pathname]); });
  window.addEventListener('popstate', (e) => render(['back to ' + location.pathname + ' state=' + JSON.stringify(e.state)]));
  document.getElementById('q').addEventListener('input', (e) => { document.title = 'typing ' + e.target.value; });
  localStorage.setItem('visits', '1'); console.log && 0;
  const s = document.createElement('script'); s.textContent = 'window.DYN = 42;'; document.head.appendChild(s);
  new IntersectionObserver((es) => es.forEach(x => x.target.setAttribute('data-seen', '1'))).observe(app);
</script></body></html>`;
__pp.load(html, 'https://site.test/home');
os.setTimeout(() => { try {
  PR('title:', __pp.title(), '| LIB_LOADED', globalThis.LIB_LOADED, '| DYN', globalThis.DYN, '| storage k', localStorage.getItem('k'));
  let snap = __pp.snapshot(); PR("SNAP", snap.slice(0, 900));
  const ppid = (sel) => document.querySelector(sel).__ppid;
  __pp.click(ppid('#spa')); snap = __pp.snapshot(); PR('after spa click:', (/id="app">(.*?)<\/div>/.exec(snap) || [0,'(none)'])[1]);
  __pp.back(); 
  os.setTimeout(() => {
    PR('after back:', (/id="app">(.*?)<\/div>/.exec(__pp.snapshot()) || [0,'(none)'])[1]);
    __pp.click(ppid('#q')); PR('focus:', __pp.focusInfo());
    __pp.type('ps5 homebrew', true); PR('title now:', __pp.title());
    __pp.click(ppid('#lnk'));
  }, 20);
 } catch (e) { PR('TEST ERROR', e, e.stack); } }, 50);
