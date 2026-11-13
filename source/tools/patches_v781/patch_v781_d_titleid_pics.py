# v7.81 (d): Title ID -> PSPL47000 e immagini pic0/pic1 sostituite
import io, os, shutil, json, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)

NEW = "PSPL47000"
OLD = "PPSA01475"

# --- param.json: titleId e contentId
pj = os.path.join(ROOT, 'sce_sys/param.json')
d = json.loads(load('sce_sys/param.json'))
d['titleId'] = NEW
# contentId: UP9000-PPSA01475_00-PSPLAY3000000000 -> stesso schema col nuovo id
d['contentId'] = re.sub(r'-[A-Z0-9]+_00-', f'-{NEW}_00-', d['contentId'])
io.open(pj, 'w', encoding='utf-8').write(json.dumps(d, indent=2, ensure_ascii=False) + "\n")

# --- controlli titleId/contentId: accettano anche PSPL + 5 cifre (homebrew)
for rel in ('tools/lint.sh', 'tools/build.sh'):
    t = load(rel)
    t = t.replace('r"PPSA\\d{5}", title_id', 'r"(PPSA|PSPL)\\d{5}", title_id')
    t = t.replace('must use PPSA followed by five digits', 'must use PPSA or PSPL followed by five digits')
    t = t.replace('r"[A-Z]{2}\\d{4}-PPSA\\d{5}_00-[A-Z0-9]{16}"', 'r"[A-Z]{2}\\d{4}-(PPSA|PSPL)\\d{5}_00-[A-Z0-9]{16}"')
    save(rel, t)

# --- riferimenti in codice non generati (restano sui percorsi/HEN noti; aggiorno solo quelli
#     che indicano l'identita' mostrata e le cartelle dati dell'app)
for rel in ('src/psplay/webpanel.cpp', 'src/concepts/psplay.cpp'):
    t = load(rel)
    t = t.replace('\\"titleid\\":\\"PPSA01475\\"', f'\\"titleid\\":\\"{NEW}\\"')
    t = t.replace('"/data/homebrew/PPSA01475/assets/cheats_db.zip"', f'"/data/homebrew/{NEW}/assets/cheats_db.zip"')
    t = t.replace('{"Native GL Edition \\xC2\\xB7 PPSA01475", 3}', f'{{"Native GL Edition \\xC2\\xB7 {NEW}", 3}}')
    t = t.replace('row("Title ID", "PPSA01475", true)', f'row("Title ID", "{NEW}", true)')
    save(rel, t)

# --- immagini pic0/pic1
for pic in ('pic0.dds', 'pic1.dds'):
    shutil.copyfile(os.path.join(HERE, 'files', 'pic.dds'), os.path.join(ROOT, 'sce_sys', pic))
print('patch_v781_d_titleid_pics: ok ->', d['titleId'], d['contentId'])
