let clip = '', saved = {};
__N.clipSet = (t) => { clip = t; }; __N.clipGet = () => clip;
__N.pwSave = (o, u, p) => { saved[o] = { user: u, pass: p }; }; __N.pwGet = (o) => saved[o] || null;
__pp.load('<html><body><button id="cp">Copy code</button><textarea id="hid" style="position:absolute;left:-9999px">PROMO-2026</textarea>' +
  '<form id="lf"><input id="u" name="user"><input id="p" type="password" name="pass"><button id="go">Log in</button></form>' +
  '<script>document.getElementById("cp").onclick = () => { const t = document.getElementById("hid"); t.select(); document.execCommand("copy"); };' +
  'document.getElementById("lf").addEventListener("submit", (e) => e.preventDefault());</script></body></html>', 'https://shop.test/login');
os.setTimeout(() => {
  __pp.snapshot();
  __pp.click(document.getElementById('cp').__ppid); PR('execCommand copy ->', clip);
  navigator.clipboard.writeText('via clipboard API').then(() => navigator.clipboard.readText()).then((t) => PR('clipboard API ->', t));
  __pp.click(document.getElementById('u').__ppid); __pp.type('mario', false);
  __pp.click(document.getElementById('p').__ppid); __pp.type('s3cret', true);
  PR('saved login:', JSON.stringify(saved));
  __pp.load('<html><body><form><input id="u" name="user"><input id="p" type="password"></form></body></html>', 'https://shop.test/login');
  os.setTimeout(() => PR('next visit filled:', document.getElementById('u').value, '/', document.getElementById('p').value), 400);
}, 20);
