// panel-width.js <pin> [widths...]: is the web panel wider than the screen? (one long file name once made it so)
// Run it while a service with something in its queue is up (scene.sh, or any test left running). For each width it
// prints the screen's width and the page's: they must be equal.
const { chromium } = require(process.env.PLAYWRIGHT || 'playwright');
(async () => {
  const [pin, ...widths] = process.argv.slice(2);
  const browser = await chromium.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', args: ['--no-sandbox', '--no-proxy-server'] });
  for (const width of widths.length ? widths : ['320', '360', '412', '768', '1280']) {
    const ctx = await browser.newContext({ viewport: { width: Number(width), height: 900 }, deviceScaleFactor: 2, isMobile: true, hasTouch: true });
    const page = await ctx.newPage();
    await page.goto('http://127.0.0.1:7777/?pin=' + pin);
    await page.waitForTimeout(2500);
    const r = await page.evaluate(() => ({ screen: document.documentElement.clientWidth, page: document.documentElement.scrollWidth, items: document.querySelectorAll('.item').length }));
    console.log(width, JSON.stringify(r), r.page === r.screen ? 'fits' : 'TOO WIDE');
    await ctx.close();
  }
  await browser.close();
})();
