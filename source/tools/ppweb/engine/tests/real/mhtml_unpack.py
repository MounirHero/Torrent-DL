# MHTML (as saved by Chrome) -> a local page: every part becomes a file, every reference points to it
import email, os, re, sys, html as H
from email import policy
from urllib.parse import urljoin
src, out = sys.argv[1], sys.argv[2]
os.makedirs(out + '/res', exist_ok=True)
m = email.message_from_binary_file(open(src, 'rb'), policy=policy.default)
parts = list(m.iter_parts())
ext = {'text/css': 'css', 'image/png': 'png', 'image/jpeg': 'jpg', 'image/gif': 'gif', 'image/webp': 'webp', 'image/svg+xml': 'svg', 'image/avif': 'avif', 'text/html': 'html'}
files = {}   # key (url or cid:) -> local path
main = None
for i, p in enumerate(parts):
    ct = p.get_content_type(); loc = p.get('Content-Location', ''); cid = (p.get('Content-ID', '') or '').strip('<>')
    if main is None and ct == 'text/html': main = (p, loc); continue
    path = f'{out}/res/{i:04d}.{ext.get(ct, "bin")}'
    data = p.get_payload(decode=True) or b''
    open(path, 'wb').write(data)
    url = 'file://' + os.path.abspath(path)
    if loc: files[loc] = url
    if cid: files['cid:' + cid] = url
def local(ref, base):
    r = ref.strip()
    if r in files: return files[r]
    a = urljoin(base, H.unescape(r))
    return files.get(a)
def fix_css(css, base):
    css = re.sub(r'url\(\s*([\'"]?)([^\'")]+)\1\s*\)', lambda mm: f'url("{local(mm.group(2), base) or mm.group(2)}")', css)
    css = re.sub(r'@import\s+([\'"])([^\'"]+)\1', lambda mm: f'@import "{local(mm.group(2), base) or mm.group(2)}"', css)
    return css
# the style sheets themselves
for i, p in enumerate(parts):
    if p.get_content_type() == 'text/css':
        path = f'{out}/res/{i:04d}.css'
        try: css = open(path, encoding='utf-8', errors='replace').read()
        except Exception: continue
        open(path, 'w', encoding='utf-8').write(fix_css(css, p.get('Content-Location', '')))
p, base = main
raw = p.get_payload(decode=True) or b''
cs = p.get_content_charset() or 'utf-8'
try: doc = raw.decode(cs if cs.lower() not in ('us-ascii', 'ascii') else 'utf-8')
except Exception: doc = raw.decode('utf-8', 'replace')
def attr(mm):
    name, q, val = mm.group(1), mm.group(2), mm.group(3)
    if name.lower() == 'srcset':
        cand = []
        for c in val.split(','):
            bits = c.strip().split(); 
            if not bits: continue
            u = local(bits[0], base) or bits[0]; cand.append(' '.join([u] + bits[1:]))
        return f'{name}={q}{", ".join(cand)}{q}'
    if name.lower() == 'style': return f'{name}={q}{fix_css(val, base)}{q}'
    u = local(val, base)
    return f'{name}={q}{u if u else val}{q}'
doc = re.sub(r'\b(src|href|srcset|poster|style)=(["\'])(.*?)\2', attr, doc, flags=re.S | re.I)
doc = re.sub(r'(<style[^>]*>)(.*?)(</style>)', lambda mm: mm.group(1) + fix_css(mm.group(2), base) + mm.group(3), doc, flags=re.S | re.I)
open(out + '/page.html', 'w', encoding='utf-8').write(doc)
print(f'{os.path.basename(src)}: {len(files)} resources -> {out}/page.html ({len(doc)} chars), origin {base}')
