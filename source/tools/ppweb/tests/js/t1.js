const t0 = Date.now();
const { window, document } = __ppdom_parse('<html><head><title>T</title></head><body><div id="a" class="x">hi <b>there</b></div><ul></ul></body></html>');
const ul = document.querySelector('ul');
for (let i = 0; i < 3; i++) { const li = document.createElement('li'); li.textContent = 'item ' + i; ul.appendChild(li); }
let clicked = 0;
document.getElementById('a').addEventListener('click', (e) => { clicked++; e.target.classList.add('clicked'); });
document.getElementById('a').dispatchEvent(new window.Event('click', { bubbles: true }));
let muts = 0;
try { const mo = new window.MutationObserver((l) => { muts += l.length; }); mo.observe(document.body, { childList: true, subtree: true, attributes: true }); } catch (e) { print('MO error ' + e); }
document.body.insertAdjacentHTML('beforeend', '<p>added</p>');
print('clicked=' + clicked + ' html=' + document.documentElement.outerHTML);
Promise.resolve().then(() => print('mutations seen: ' + muts + '  time ' + (Date.now() - t0) + ' ms'));
