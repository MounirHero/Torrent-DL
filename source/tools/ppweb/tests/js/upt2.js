let posted = null, reqs = [];
__N.fsList = (d) => d === '/tmp/fstest' ? 'sub\td\t0\na.txt\tf\t6\n' : d === '/tmp/fstest/sub' ? 'data.bin\tf\t18\n' : null;
__N.fsRead = (p) => { const s = p.endsWith('data.bin') ? 'hello\0world-binary' : 'notes\n'; const u = new Uint8Array(s.length); for (let i = 0; i < s.length; i++) u[i] = s.charCodeAt(i); return u.buffer; };
__N.navBin = (url, body, ctype) => { posted = { url, len: body.length, ctype: ctype.slice(0, 30), hasNul: body.indexOf('\0') >= 0, hasName: body.indexOf('filename="data.bin"') >= 0 }; };
__N.req = (id, m, u, b, h, bin) => { reqs.push({ m, bin, len: b.length, ct: (/content-type: ([^\r]*)/.exec(h) || [0, '?'])[1].slice(0, 30) }); };
__pp.load('<html><body><form id="f" method="post" action="/upload" enctype="multipart/form-data"><input name="title" value="save"><input id="fi" type="file" name="doc"><button id="go">Send</button></form><p id="o"></p>' +
  '<script>document.getElementById("fi").addEventListener("change", (e) => { const f = e.target.files[0]; f.arrayBuffer().then(b => { document.getElementById("o").textContent = f.name + " " + f.size + " " + f.type + " bytes " + b.byteLength; }); });</script></body></html>', 'https://up.test/');
const rowsNow = () => { __pp.snapshot(); return Array.from(document.querySelectorAll('div')).filter(d => d.__pppick); };
const clickRow = (label) => { const r = rowsNow().find(d => d.textContent.indexOf(label) >= 0); if (!r) { PR('no row: ' + label); return; } __pp.click(r.__ppid); };
os.setTimeout(() => {
  __pp.snapshot(); __pp.click(document.getElementById('fi').__ppid);
  PR('roots:', rowsNow().map(r => r.textContent.trim().slice(0, 14)).join(' | '));
  clickRow('Test folder'); PR('in folder:', rowsNow().map(r => r.textContent.trim()).join(' | '));
  clickRow('sub'); clickRow('data.bin');
  os.setTimeout(() => {
    PR('change event saw:', document.getElementById('o').textContent);
    __pp.snapshot(); __pp.click(document.getElementById('go').__ppid);
    PR('form posted:', JSON.stringify(posted));
    const fd = new FormData(); fd.append('a', '1'); fd.append('f', new File(['xy\0z'], 'x.bin')); fetch('/api', { method: 'POST', body: fd });
    PR('fetch with FormData:', JSON.stringify(reqs));
  }, 30);
}, 20);
