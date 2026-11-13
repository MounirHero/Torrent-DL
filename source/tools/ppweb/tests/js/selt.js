__pp.load(`<html><body><select id="s"><option value="it">Italiano</option><option value="en">English</option><option value="fr">Francais</option></select><p id="o">-</p>
<script>document.getElementById('s').addEventListener('change', e => document.getElementById('o').textContent = 'chosen ' + e.target.value);
document.write('<p id="w">written by document.write</p><script>window.WR=1<\\/script>');</script><base href="https://cdn.example.org/sub/"></body></html>`, 'https://t.test/a/b.html');
os.setTimeout(() => {
  __pp.snapshot();
  PR('document.write:', document.getElementById('w') ? document.getElementById('w').textContent : 'NO', '| script inside ran:', globalThis.WR);
  const s = document.getElementById('s'); __pp.click(s.__ppid);
  const snap = __pp.snapshot(); PR('list opened:', snap.includes('Francais') && snap.includes('position:absolute'));
  // click the third row
  const rows = Array.from(document.querySelectorAll('div')).filter(d => d.__pppick); __pp.snapshot(); __pp.click(rows[2].__ppid);
  PR('after pick:', document.getElementById('o').textContent, '| select value', s.value, '| list closed', !Array.from(document.querySelectorAll('div')).some(d => d.__pppick));
}, 20);
