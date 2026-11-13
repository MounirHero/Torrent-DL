# v9.13 (c): Browser "Unable to initialise the font system" + "Message translations failed to load" (console, v9.12).
#  Both come from NetSurf's resource path list: filepath_generate() keeps only the folders it can see as folders
#  (stat, + opendir since v9.08). The console log proves /app0 FILES are readable (evoX catalogs load via access+fopen)
#  but nothing proves /app0 FOLDERS can be queried - if not, the list is empty and Messages and fonts both fail.
#  Fix without guessing which calls the sandbox allows: PS Play copies the browser assets, listed in a manifest built
#  here (no folder listing needed), to /data/ps_play/browser - NetSurf's FIRST resource/font path, a normal folder.
#  Self-healing (re-copies missing/size-changed files), runs in the browser thread before NetSurf starts, and logs
#  what works on /app0 (stat/opendir/access) for diagnosis.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
SRC = os.path.normpath(os.path.join(HERE, '../netsurf/browser_assets'))
rows = []
for d, _, fs in os.walk(SRC):
    for f in fs:
        full = os.path.join(d, f)
        rows.append((os.path.relpath(full, SRC).replace(os.sep, '/'), os.path.getsize(full)))
rows.sort()
os.makedirs(os.path.join(ROOT, 'assets/browser'), exist_ok=True)
io.open(os.path.join(ROOT, 'assets/browser/manifest.txt'), 'w', encoding='utf-8', newline='\n').write(
    ''.join('%s\t%d\n' % r for r in rows))

p = load('src/concepts/psplay.cpp')
p = rep(p, '''    static void *ns_thread_main(void *)
    {''', '''    // v9.13: copy the browser assets (manifest.txt, no folder listing) to /data/ps_play/browser, NetSurf's first path
    static void ns_stage_assets()
    {
        {
            struct stat st;
            errno = 0;
            const int s = ::stat("/app0/assets/browser/res", &st);
            const int se = errno;
            DIR *d = ::opendir("/app0/assets/browser/res");
            const int de = d ? 0 : errno;
            if (d)
                ::closedir(d);
            errno = 0;
            const int a = ::access("/app0/assets/browser/res/Messages", R_OK);
            const int ae = errno;
            PPL_I("browser", "app0: stat dir %s (errno %d), opendir %s (errno %d), access Messages %s (errno %d)",
                  s == 0 ? "ok" : "FAIL", se, d ? "ok" : "FAIL", de, a == 0 ? "ok" : "FAIL", ae);
        }
        FILE *m = std::fopen("/app0/assets/browser/manifest.txt", "r");
        if (m == nullptr)
        {
            PPL_I("browser", "assets: manifest missing (errno %d)", errno);
            return;
        }
        const std::string dst = std::string(psplay::dp("/data/ps_play/browser")) + "/";
        std::vector<char> buf(256u * 1024u);
        char line[600];
        int total = 0, copied = 0, kept = 0, failed = 0;
        while (std::fgets(line, sizeof line, m) != nullptr)
        {
            char *tab = std::strchr(line, '\\t');
            if (tab == nullptr)
                continue;
            *tab = 0;
            const long long want = std::atoll(tab + 1);
            const std::string rel = line, out = dst + rel, part = out + ".part";
            ++total;
            struct stat ds;
            if (::stat(out.c_str(), &ds) == 0 && static_cast<long long>(ds.st_size) == want)
            {
                ++kept;
                continue;
            }
            for (std::size_t q = 1; (q = out.find('/', q)) != std::string::npos; ++q) // every folder of the path
                ::mkdir(out.substr(0, q).c_str(), 0777);
            FILE *in = std::fopen((std::string("/app0/assets/browser/") + rel).c_str(), "rb");
            FILE *o = in ? std::fopen(part.c_str(), "wb") : nullptr;
            bool ok = in != nullptr && o != nullptr;
            long long n = 0;
            while (ok)
            {
                const std::size_t r = std::fread(buf.data(), 1, buf.size(), in);
                if (r == 0)
                    break;
                if (std::fwrite(buf.data(), 1, r, o) != r)
                    ok = false;
                n += static_cast<long long>(r);
            }
            if (in)
                std::fclose(in);
            if (o && std::fclose(o) != 0)
                ok = false;
            if (ok && n == want && ::rename(part.c_str(), out.c_str()) == 0)
                ++copied;
            else
            {
                ++failed;
                ::unlink(part.c_str());
                PPL_I("browser", "assets: copy FAILED %s (%lld of %lld B, errno %d)", rel.c_str(), n, want, errno);
            }
        }
        std::fclose(m);
        PPL_I("browser", "assets in %s: %d files (%d copied, %d already there, %d failed)", dst.c_str(), total, copied,
              kept, failed);
    }
    static void *ns_thread_main(void *)
    {''')
p = rep(p, '''            std::setvbuf(stderr, nullptr, _IONBF, 0);
        netsurf_fb_main(7, argv);''', '''            std::setvbuf(stderr, nullptr, _IONBF, 0);
        ns_stage_assets(); // v9.13
        netsurf_fb_main(7, argv);''')
save('src/concepts/psplay.cpp', p)
print('patch_v913_c_netsurf_stage: ok (%d files in the manifest)' % len(rows))
