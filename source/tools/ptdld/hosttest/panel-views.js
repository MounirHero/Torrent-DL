// panel-views.js <pin> <output folder>: every view of the web panel, on a phone and on a desktop, with its dialogs
const { chromium } = require(process.env.PLAYWRIGHT || 'playwright');
(async () => {
  const [pin, out] = process.argv.slice(2);
  const browser = await chromium.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', args: ['--no-sandbox', '--no-proxy-server'] });
  const errors = [];
  for (const [tag, vp, mobile] of [['phone', { width: 412, height: 915 }, true], ['desk', { width: 1440, height: 900 }, false]]) {
    const ctx = await browser.newContext({ viewport: vp, deviceScaleFactor: mobile ? 2 : 1, isMobile: mobile, hasTouch: mobile });
    const page = await ctx.newPage();
    page.on('pageerror', e => errors.push(tag + ': ' + e));
    await page.goto('http://127.0.0.1:7777/?pin=' + pin);
    await page.evaluate(() => { try { localStorage.removeItem('ptdl_view'); } catch (e) {} });
    await page.goto('http://127.0.0.1:7777/?pin=' + pin);
    await page.waitForTimeout(2500);
    await page.screenshot({ path: `${out}/${tag}-1-downloads.png`, fullPage: mobile });
    await page.evaluate(() => search('open water'));
    await page.waitForTimeout(3500);
    await page.screenshot({ path: `${out}/${tag}-2-search.png`, fullPage: mobile });
    await page.evaluate(() => show('cloud')); await page.waitForTimeout(800);
    await page.screenshot({ path: `${out}/${tag}-3-cloud.png`, fullPage: mobile });
    await page.evaluate(() => show('set')); await page.waitForTimeout(800);
    await page.screenshot({ path: `${out}/${tag}-4-settings.png`, fullPage: mobile });
    await page.evaluate(() => { show('dl'); const t = (window.lastItems || []).find(i => i.kind === 'bt'); if (t) openFiles(t.id); });
    await page.waitForTimeout(1200);
    await page.screenshot({ path: `${out}/${tag}-5-files.png` });
    await page.evaluate(() => { modal('#filebox', false); openAcct('pm'); }); await page.waitForTimeout(800);
    await page.screenshot({ path: `${out}/${tag}-6-key.png` });
    await page.evaluate(() => { $('#actclose').click(); openCloud('rd'); }); await page.waitForTimeout(1500);
    await page.screenshot({ path: `${out}/${tag}-7-cloudfiles.png` });
    await ctx.close();
  }
  console.log('page errors:', errors.length ? errors.join(' | ') : 'none');
  await browser.close();
})();
