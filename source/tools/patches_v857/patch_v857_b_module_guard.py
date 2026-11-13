# v8.57: extends tools/check_imports.py - the build also stops if the app starts requiring a system
# module it did not require before (tools/allowed_modules.txt). A new module appeared silently in v8.57
# (libkernel_sys.sprx, pulled in by one unused function); if the console refused to load it, the app
# would not start at all.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'tools/check_imports.py')
s = io.open(p, encoding='utf-8').read()
old = "print('import check ok: %d imports, none browser-only or known missing' % len(imports))"
assert s.count(old) == 1
s = s.replace(old, '''# v8.57: modules the app needs at start must be ones it already needed
allowed_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'allowed_modules.txt')
if os.path.exists(allowed_path):
    allowed = {l.strip() for l in open(allowed_path) if l.strip() and not l.startswith('#')}
    needed = set()
    for cand in ('llvm-readelf', 'readelf', '/usr/bin/readelf'):
        out = syms([cand, '-d', elf])
        if out:
            needed = {l.split('[')[1].split(']')[0] for l in out if 'NEEDED' in l and '[' in l}
            break
    new = sorted(needed - allowed)
    if new:
        print('import check FAILED: the app now needs new system modules at start: ' + ', '.join(new))
        print('  if the console refused one, PS Play would not start. Find the import that pulled it in.')
        sys.exit(1)
print('import check ok: %d imports, none browser-only or known missing; modules unchanged' % len(imports))''')
io.open(p, 'w', encoding='utf-8').write(s)
io.open(os.path.join(ROOT, 'tools/allowed_modules.txt'), 'w').write(
    '# system modules PS Play is allowed to need at start (v8.57). Adding one needs a console test.\n'
    'libSceAgc.prx\nlibSceAgcDriver.prx\nlibSceAudioOut.sprx\nlibSceLibcInternal.sprx\nlibScePad.sprx\n'
    'libScePosixForWebKit.sprx\nlibSceSystemService.sprx\nlibSceUserService.sprx\nlibSceVideoOut.sprx\nlibkernel.sprx\n')
print('check_imports_modules: ok')
