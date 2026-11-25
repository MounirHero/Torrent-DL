// panel-ask.js <pin> <output folder>: "Ask where to save each download" on - the panel asks before anything is sent.
// A link (to a USB-like folder: /data/Backups here), a file (default folders), a link cancelled. Prints what the panel
// said; the queue (ctl LIST) shows where things went. Needs the service and srv.py on 8099, like panel-folders.js.
const { chromium } = require(process.env.PLAYWRIGHT || 'playwright');
(async () => {
  const [pin, out] = process.argv.slice(2);
  const browser = await chromium.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', args: ['--no-sandbox', '--no-proxy-server'],
                                          env: { ...process.env, LANG: 'C.UTF-8', LC_ALL: 'C.UTF-8' } });
  const ctx = await browser.newContext({ viewport: { width: 412, height: 900 }, deviceScaleFactor: 2, isMobile: true, hasTouch: true });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(String(e)));
  const shot = async n => { await page.waitForTimeout(500); await page.screenshot({ path: `${out}/${n}.png` }); };
  const toast = async () => (await page.textContent('#toast')).trim();
  const open = async () => page.evaluate(() => getComputedStyle(document.querySelector('#dirbox')).display !== 'none');
  await page.goto('http://127.0.0.1:7777/?pin=' + pin);
  await page.waitForTimeout(1200);
  await page.evaluate(() => fetch('/api/settings', {method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'}, body: 'ask_dir=1'}));
  await page.reload(); await page.waitForTimeout(2200);
  console.log('"Save to" shown:', await page.isVisible('.saveto'), '| note:', (await page.textContent('#destnote')).trim());
  await shot('a1-panel');
  await page.fill('#q', 'http://127.0.0.1:8099/2000000/ask-clip.mp4'); await page.click('#go'); await page.waitForTimeout(900);
  console.log('chooser open after Download:', await open(), '|', (await page.textContent('#dirtitle')).trim());
  await shot('a2-asked');
  await page.click('#dirlist .item >> text=Console storage'); await page.waitForTimeout(800);
  await page.click('#dirlist .item >> text=Backups'); await page.waitForTimeout(800);
  console.log('button:', (await page.textContent('#diruse')).trim());
  await shot('a3-folder');
  await page.click('#diruse'); await page.waitForTimeout(700);
  console.log('toast:', await toast(), '| chooser open:', await open());
  await page.setInputFiles('#file', { name: 'asked.txt', mimeType: 'text/plain', buffer: Buffer.from('asked first\n') });
  await page.waitForTimeout(800);
  console.log('chooser open after a file:', await open(), '|', (await page.textContent('#dirtitle')).trim());
  await page.click('#dirdef'); await page.waitForTimeout(1500);
  console.log('upload line:', (await page.textContent('#ups')).trim());
  await page.fill('#q', 'http://127.0.0.1:8099/2000000/never.mp4'); await page.click('#go'); await page.waitForTimeout(800);
  await page.click('#dircancel'); await page.waitForTimeout(400);
  console.log('after Cancel:', await toast(), '| chooser open:', await open());
  console.log('page errors:', errors.length ? errors.join(' | ') : 'none');
  await browser.close();
})();
