# MHTML (Chrome "Download page") -> one self-contained HTML file: stylesheets inlined (with @import and media),
# images / CSS url()s as data: URIs, scripts and noscript removed (neither engine runs scripts here)
import email, re, sys, base64
from email import policy
from urllib.parse import urljoin
msg = email.message_from_bytes(open(sys.argv[1], 'rb').read(), policy=policy.default)
parts = [p for p in msg.walk() if not p.is_multipart()]
by_loc = {}
for p in parts:
    data = p.get_payload(decode=True) or b''
    for key in (p.get('Content-Location'), ('cid:' + p.get('Content-ID').strip('<>')) if p.get('Content-ID') else None):
        if key: by_loc[key] = (p.get_content_type(), data)
main = next(p for p in parts if p.get_content_type() == 'text/html')
base = main.get('Content-Location', '')
html = main.get_payload(decode=True).decode(main.get_content_charset() or 'utf-8', 'replace')
def data_uri(url, ref):
    u = urljoin(ref, url)
    r = by_loc.get(u) or by_loc.get(url)
    if not r: return None
    return 'data:%s;base64,%s' % (r[0], base64.b64encode(r[1]).decode())
def css_of(url, ref, depth=0):
    u = urljoin(ref, url); r = by_loc.get(u) or by_loc.get(url)
    if not r or depth > 8: return None
    return fix_css(r[1].decode('utf-8', 'replace'), u, depth)
def fix_css(css, ref, depth=0):
    def imp(m):
        url = m.group(2) or m.group(3); media = (m.group(4) or '').strip()
        inner = css_of(url, ref, depth + 1)
        if inner is None: return ''
        return '@media %s {\n%s\n}' % (media, inner) if media and media != 'all' else inner
    css = re.sub(r'@import\s+(url\(\s*["\']?([^"\')]+)["\']?\s*\)|["\']([^"\']+)["\'])\s*([^;]*);', imp, css)
    def u(m):
        url = m.group(1).strip().strip('"\'')
        if url.startswith('data:') or url.startswith('#'): return m.group(0)
        d = data_uri(url, ref)
        return 'url("%s")' % d if d else m.group(0)
    return re.sub(r'url\(\s*([^)]*?)\s*\)', u, css)
def link(m):
    tag = m.group(0)
    if not re.search(r'rel\s*=\s*["\']?[^"\'>]*stylesheet', tag, re.I): return tag
    href = re.search(r'href\s*=\s*["\']([^"\']+)["\']', tag)
    if not href: return ''
    css = css_of(href.group(1).replace('&amp;', '&'), base)
    if css is None: return ''
    media = re.search(r'media\s*=\s*["\']([^"\']+)["\']', tag)
    if media and media.group(1).strip() not in ('all', 'screen'): css = '@media %s {\n%s\n}' % (media.group(1), css)
    return '<style>\n' + css + '\n</style>'
html = re.sub(r'<link\b[^>]*>', link, html, flags=re.I)
html = re.sub(r'<script\b[^>]*>.*?</script>', '', html, flags=re.I | re.S)
html = re.sub(r'<noscript\b[^>]*>.*?</noscript>', '', html, flags=re.I | re.S)
html = re.sub(r'(<style\b[^>]*>)(.*?)(</style>)', lambda m: m.group(1) + fix_css(m.group(2), base) + m.group(3), html, flags=re.I | re.S)
def img(m):
    tag = m.group(0)
    def src(mm):
        d = data_uri(mm.group(2).replace('&amp;', '&'), base)
        return '%s="%s"' % (mm.group(1), d) if d else mm.group(0)
    tag = re.sub(r'\b(src)\s*=\s*"([^"]+)"', src, tag)
    tag = re.sub(r'\s(srcset|sizes)\s*=\s*"[^"]*"', '', tag)
    return tag
html = re.sub(r'<(img|source|image)\b[^>]*>', img, html, flags=re.I)
html = re.sub(r'style\s*=\s*"([^"]*url\([^"]*)"', lambda m: 'style="%s"' % fix_css(m.group(1).replace('&quot;', '"'), base).replace('"', '&quot;'), html)
open(sys.argv[2], 'w', encoding='utf-8').write(html)
print(sys.argv[2], len(html), 'bytes; base', base)
