// panel-cloud.js <pin> <output folder>: the web panel's cloud accounts, a key sign-in opened from the PS5's QR
// (#acct=pm), a torrent's files and search results a connected account already has. Phone-sized, the real service.
const { chromium } = require(process.env.PLAYWRIGHT || 'playwright');
(async () => {
  const [pin, out] = process.argv.slice(2);
  const browser = await chromium.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', args: ['--no-sandbox', '--no-proxy-server'] });
  const ctx = await browser.newContext({ viewport: { width: 412, height: 915 }, deviceScaleFactor: 2, isMobile: true, hasTouch: true });
  const page = await ctx.newPage();
  const errors = []; page.on('pageerror', e => errors.push(String(e)));
  await page.goto('http://127.0.0.1:7777/?pin=' + pin);
  await page.waitForTimeout(2500);
  await page.evaluate(() => document.querySelector('#queue').scrollIntoView());
  await page.screenshot({ path: out + '/w1-queue.png' });
  await page.evaluate(() => document.querySelector('#acctcard').scrollIntoView());
  await page.waitForTimeout(300);
  await page.screenshot({ path: out + '/w2-accounts.png' });
  await page.goto('http://127.0.0.1:7777/?pin=' + pin + '#acct=pm');
  await page.waitForTimeout(2000);
  await page.screenshot({ path: out + '/w3-key-from-qr.png' });
  await page.click('#actclose');
  await page.evaluate(() => { const t = (window.lastItems || []).find(i => i.kind === 'bt'); if (t) openFiles(t.id); });
  await page.waitForTimeout(1200);
  await page.screenshot({ path: out + '/w4-files.png' });
  await page.click('#fclose');
  await page.fill('#q', 'open water'); await page.click('#find');
  await page.waitForTimeout(4000);
  await page.evaluate(() => document.querySelector('#results').scrollIntoView());
  await page.screenshot({ path: out + '/w5-search.png' });
  console.log('page errors:', errors.length ? errors.join(' | ') : 'none');
  await browser.close();
})();
