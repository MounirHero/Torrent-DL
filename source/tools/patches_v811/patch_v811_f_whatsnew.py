# v8.11 (f): this version's notes become assets/whatsnew.txt; the Shop Settings tab reads the
# real version (it showed a hard-coded "v8.06").
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
os.makedirs(os.path.join(ROOT, 'assets'), exist_ok=True)
shutil.copyfile(os.path.join(HERE, 'files_whatsnew.md'), os.path.join(ROOT, 'assets/whatsnew.txt'))
s = load('src/concepts/psplay.cpp')
s = rep(s, '''        add("PS Play Native GL v8.06", "PSPL47000");''', '''        {
            // v8.11: the real version, written by the build into assets/app_version.txt
            std::string ver = "PS Play Native GL";
            if (FILE *vf = std::fopen("/app0/assets/app_version.txt", "rb"))
            {
                char vb[96] = {0};
                if (std::fgets(vb, sizeof(vb), vf))
                {
                    vb[std::strcspn(vb, "\\r\\n")] = 0;
                    if (vb[0]) ver = vb;
                }
                std::fclose(vf);
            }
            add(ver, "PSPL47000");
        }''')
save('src/concepts/psplay.cpp', s)
print('patch_v811_f_whatsnew: ok')
