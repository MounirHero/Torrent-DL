import json, glob, os, re, collections, sys
IMG = re.compile(r'\.(png|jpe?g|webp|gif)(\?|$)', re.I)
DL = re.compile(r'(\.(pkg|zip|rar|7z|iso|bin|elf)(\?|$))|^magnet:|drive\.google|mediafire|1fichier|mega\.nz|pixeldrain|gofile|akirabox', re.I)
def walk(o, path, out):
    if isinstance(o, list):
        if o and all(isinstance(x, dict) for x in o[:20]) and len(o) >= 3: out.append((path, o))
        for i, x in enumerate(o[:3]): walk(x, path + '[%d]' % i, out)
    elif isinstance(o, dict):
        for k, v in o.items(): walk(v, path + '.' + k, out)
for f in sorted(glob.glob('ref/*.json')):
    try: d = json.load(open(f, encoding='utf-8-sig'))
    except Exception as e: print(os.path.basename(f), 'JSON ERR', str(e)[:60]); continue
    arrs = []; walk(d, '$', arrs)
    if not arrs: print(os.path.basename(f), type(d).__name__, 'nessun array di oggetti'); continue
    path, items = max(arrs, key=lambda a: len(a[1]))
    keys = collections.Counter(); imgk = collections.Counter(); dlk = collections.Counter()
    def scan(o, pre=''):
        if isinstance(o, dict):
            for k, v in o.items():
                kk = pre + k; keys[kk] += 1
                if isinstance(v, str):
                    if IMG.search(v) or (v.startswith('http') and re.search(r'image|cover|icon|img|poster|thumb|banner', kk, re.I)): imgk[kk] += 1
                    if DL.search(v): dlk[kk] += 1
                elif isinstance(v, (dict, list)): scan(v, kk + '.')
        elif isinstance(o, list):
            for x in o[:8]: scan(x, pre.rstrip('.') + '[].')
    for it in items: scan(it)
    name = os.path.basename(f).replace('evoX-CoreOS-main__', '')[:34]
    print('%-34s %-28s %d voci' % (name, path[:28], len(items)))
    print('    chiavi:', ', '.join('%s(%d)' % (k, c) for k, c in keys.most_common(12)))
    print('    immagini:', dict(imgk.most_common(4)), ' link:', dict(dlk.most_common(4)))
