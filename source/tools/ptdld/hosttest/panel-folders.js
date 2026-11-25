// panel-folders.js <pin> <output folder>: the web panel's folder chooser, driven like a person on a phone would.
// Opens "Save to", walks into a folder, makes a new one, uses it, sends a link and a file there; takes a picture of each
// step. The service must be up (update-test.sh leaves one running, or start build/hosttest/ptdld_host by hand) with
// a local file server on 8099 (srv.py). Prints what the panel said; the queue (ctl LIST) shows where things went.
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
  await page.goto('http://127.0.0.1:7777/?pin=' + pin);
  await page.waitForTimeout(1200);
  // this walk is about "Save to", which shows with "Ask where to save each download" off (panel-ask.js does it on)
  const setAsk = v => page.evaluate(v => fetch('/api/settings', {method: 'POST', headers: {'Content-Type': 'application/x-www-form-urlencoded'}, body: 'ask_dir=' + v}), v);
  await setAsk(0); await page.reload(); await page.waitForTimeout(2200);
  await shot('p1-panel');
  await page.click('#destbtn'); await page.waitForTimeout(800); await shot('p2-places');                 // nothing chosen yet: the places
  await page.click('#dirlist .item >> text=Console storage'); await page.waitForTimeout(800); await shot('p3-data');
  await page.click('#dirlist .item >> text=Backups'); await page.waitForTimeout(800);
  await page.click('#dirmkbtn'); await page.fill('#dirname', 'From my phone'); await page.click('#dirmk'); await page.waitForTimeout(900);
  await shot('p4-new-folder');
  console.log('path after the new folder:', await page.textContent('#dirpath'));
  await page.click('#diruse'); await page.waitForTimeout(400);
  console.log('toast:', await toast(), '| button:', await page.textContent('#destbtn'));
  await page.fill('#q', 'http://127.0.0.1:8099/2000000/clip.mp4'); await page.click('#go'); await page.waitForTimeout(600);
  console.log('toast after the link:', await toast());
  await page.setInputFiles('#file', { name: 'notes è.txt', mimeType: 'text/plain', buffer: Buffer.from('hello from the panel\n') });
  await page.waitForTimeout(1500);
  console.log('upload line:', (await page.textContent('#ups')).trim());
  await shot('p5-sent');
  // a reload keeps the choice (this browser remembers it)
  await page.reload(); await page.waitForTimeout(1500);
  console.log('after a reload:', await page.textContent('#destbtn'));
  // the default folder for torrents, from Settings
  await page.click('#chg_tr'); await page.waitForTimeout(800);
  await page.click('#dirlist .item >> nth=0'); await page.waitForTimeout(800);   // up to /data
  await page.click('#dirlist .item >> text=download'); await page.waitForTimeout(800);
  await page.click('#diruse'); await page.waitForTimeout(1500);
  console.log('default for torrents now:', await page.textContent('#dir_tr'));
  await page.click('#destbtn'); await page.waitForTimeout(800); await page.click('#dirdef'); await page.waitForTimeout(400);
  console.log('back to the defaults:', await page.textContent('#destbtn'), '|', await page.textContent('#destnote'));
  const wide = await page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
  console.log('page wider than the screen by', wide, 'px; page errors:', errors.length ? errors.join(' | ') : 'none');
  await browser.close();
})();
