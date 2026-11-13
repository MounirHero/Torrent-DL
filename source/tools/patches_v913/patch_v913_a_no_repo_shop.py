# v9.13 (a): "Homebrew Repository" out of the Shop: it overlaps the Payload Hub catalog (user's request).
#  The repo-database format stays readable (catalog_parse) if someone adds that URL as their own catalog.
import io, os, re
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
p = load('src/concepts/psplay.cpp')
p2, n = re.subn(r'\n            ShopCatalog rc; // v9\.12: PS5-Repository-List[^\n]*\n(?:            rc\.[^\n]*\n)+            catalogs_\.push_back\(std::move\(rc\)\);', '', p)
assert n == 1, n
save('src/concepts/psplay.cpp', p2)
print('patch_v913_a_no_repo_shop: ok')
