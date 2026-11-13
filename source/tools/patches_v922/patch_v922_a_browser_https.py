# v9.22 (a): browser "does not load pages, does not search" (user, v9.21). NetSurf 3.11 content/fetchers/curl.c always
#  sets CURLOPT_SSL_VERIFYPEER=1 (unless the user accepted a certificate) and gives curl a CA list ONLY when the
#  "ca_bundle" option is set; the PS5 has no system CA store and our Choices had none -> every HTTPS page (the DuckDuckGo
#  homepage, every search) ended in a certificate error. (PS Play's own downloads work because pp_tls falls back to
#  VERIFY_NONE without a bundle; DNS is fine - PS Play replaces getaddrinfo app-wide.)
#  Fix: Mozilla's CA list (certifi, MPL-2.0, tools/netsurf/ca/) packaged as assets/browser/res/ca-bundle.pem; Choices
#  gets ca_bundle: the user's /data/ps_play/certs/cacert.pem when present (same place pp_tls looks), else the packaged one.
import io, os, shutil
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
HERE = os.path.dirname(os.path.abspath(__file__))
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)
CA = os.path.join(HERE, '../netsurf/ca/cacert.pem')
for d in (os.path.join(HERE, '../netsurf/browser_assets/res'), os.path.join(ROOT, 'assets/browser/res')):
    if os.path.isdir(d):
        shutil.copyfile(CA, os.path.join(d, 'ca-bundle.pem'))
        ch = os.path.join(d, 'Choices')
        if os.path.exists(ch):
            t = io.open(ch, encoding='utf-8').read()
            if 'ca_bundle:' not in t:
                io.open(ch, 'a', encoding='utf-8', newline='\n').write('ca_bundle:/app0/assets/browser/res/ca-bundle.pem\n')
p = load('src/concepts/psplay.cpp')
p = rep(p, '''                                 "scale:150\\n", f); // v9.21: 1080p page, 150% zoom for a TV
            std::fclose(f);''', '''                                 "scale:150\\n", f); // v9.21: 1080p page, 150% zoom for a TV
            // v9.22: the CA list for HTTPS (no system store on the PS5): the user's copy first, else the packaged one
            const char *ca = "/app0/assets/browser/res/ca-bundle.pem";
            if (::access(psplay::dp("/data/ps_play/certs/cacert.pem"), R_OK) == 0)
                ca = psplay::dp("/data/ps_play/certs/cacert.pem");
            std::fprintf(f, "ca_bundle:%s\\n", ca);
            PPL_I("browser", "config: HTTPS certificates from %s (%s)", ca, ::access(ca, R_OK) == 0 ? "readable" : "NOT READABLE");
            std::fclose(f);''')
save('src/concepts/psplay.cpp', p)
print('patch_v922_a_browser_https: ok')
