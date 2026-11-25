// panel-torrent.js <pin> <out.png> <file>...: sends files from the web panel as a phone would and prints what each
// upload row says when it is done (a .torrent is started as a torrent on the PS5: its row says so, or why not).
const { chromium } = require(process.env.PLAYWRIGHT || 'playwright');
(async () => {
  const [pin, out, ...files] = process.argv.slice(2);
  const browser = await chromium.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', args: ['--no-sandbox', '--no-proxy-server'] });
  const ctx = await browser.newContext({ viewport: { width: 412, height: 900 }, deviceScaleFactor: 2, isMobile: true, hasTouch: true });
  const page = await ctx.newPage(); const errors = [];
  page.on('pageerror', e => errors.push(String(e)));
  await page.goto('http://127.0.0.1:7777/?pin=' + pin); await page.waitForTimeout(1500);
  await page.setInputFiles('#file', files);
  await page.waitForTimeout(1500);
  await page.screenshot({ path: out });
  console.log((await page.textContent('#ups')).replace(/\s+/g, ' ').trim());
  console.log('page errors:', errors.length ? errors.join(' | ') : 'none');
  await browser.close();
})();
