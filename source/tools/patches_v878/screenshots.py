from playwright.sync_api import sync_playwright
errors = []
with sync_playwright() as p:
    b = p.chromium.launch()
    for name, vp, mobile in (('desktop', {'width': 1440, 'height': 900}, False), ('phone', {'width': 390, 'height': 844}, True)):
        ctx = b.new_context(viewport=vp, device_scale_factor=1, is_mobile=mobile, has_touch=mobile)
        pg = ctx.new_page()
        pg.on('pageerror', lambda e, n=name: errors.append('%s pageerror: %s' % (n, e)))
        pg.on('console', lambda m, n=name: errors.append('%s console %s: %s' % (n, m.type, m.text)) if m.type in ('error', 'warning') else None)
        for route in ('dash', 'downloads', 'files', 'remote', 'iptv'):
            pg.goto('http://127.0.0.1:8765/#/' + route); pg.wait_for_timeout(900)
            pg.screenshot(path='/tmp/wp/%s_%s.png' % (name, route))
        ctx.close()
    b.close()
print('errori JS:', len(errors)); [print('  ', e) for e in errors[:12]]
