// panel.js <pin> <output png> <file to send> [height]: the web panel as a phone shows it, while a file is on its way.
// The service is the real one (host build); the upload is slowed through the browser so the picture catches it mid-way.
const { chromium } = require(process.env.PLAYWRIGHT || 'playwright');   // PLAYWRIGHT=<path to the module> when it is not on NODE_PATH
(async () => {
  const [pin, out, file, height] = process.argv.slice(2);
  const browser = await chromium.launch({
    executablePath: process.env.CHROME || '/usr/bin/google-chrome', args: ['--no-sandbox', '--no-proxy-server'],
    env: { ...process.env, LANG: 'C.UTF-8', LC_ALL: 'C.UTF-8' },
  });
  const ctx = await browser.newContext({ viewport: { width: 412, height: Number(height || 960) }, deviceScaleFactor: 2, isMobile: true, hasTouch: true });
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(String(e)));
  await page.goto('http://127.0.0.1:7777/?pin=' + pin);
  await page.waitForTimeout(2500);
  if (file) {
    const cdp = await ctx.newCDPSession(page);
    await cdp.send('Network.enable');
    await cdp.send('Network.emulateNetworkConditions', { offline: false, latency: 0, downloadThroughput: -1, uploadThroughput: 6 * 1024 * 1024 });
    await page.setInputFiles('#file', file);
    if (await page.isVisible('#dirbox')) await page.click('#dirdef');   // asked where it goes: the default folders
    await page.waitForTimeout(2400);
  }
  await page.screenshot({ path: out });
  console.log('wrote', out, 'page errors:', errors.length ? errors.join(' | ') : 'none');
  await browser.close();
})();
