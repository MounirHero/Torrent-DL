import sys, os, importlib, inspect, tempfile, pathlib, traceback, itertools
sys.path.insert(0, '/tmp/pt'); root = '/tmp/bk/ps5-backport-toolkit-master'; sys.path.insert(0, root); sys.path.insert(0, root + '/tests')
os.environ['PS5BP_HOME'] = tempfile.mkdtemp()
class MP:
    def setenv(self, k, v): os.environ[k] = str(v)
    def setattr(self, *a, **k):
        if len(a) == 3: setattr(*a)
passed = failed = skipped = 0
for modname in sys.argv[1:]:
    src = open(f"{root}/tests/{modname}.py").read()
    cut = src.find('pytest.importorskip("PyQt6")')
    if cut > 0 and src.rfind('\n', 0, cut) == cut - 1:   # module-level GUI section: keep only the part before it
        import types; m = types.ModuleType(modname); m.__file__ = f"{root}/tests/{modname}.py"; sys.modules[modname] = m
        exec(compile(src[:cut], m.__file__, 'exec'), m.__dict__)
    else:
        m = importlib.import_module(modname)
    fixtures = {n: f for n, f in vars(m).items() if getattr(f, '_fixture', False)}
    for name, fn in list(vars(m).items()):
        if not name.startswith('test_') or not callable(fn): continue
        if getattr(fn, '_skipif', False): skipped += 1; continue
        combos = [{}]
        for names, values in getattr(fn, '_params', []):
            ns = [x.strip() for x in names.split(',')]
            combos = [dict(c, **dict(zip(ns, v if len(ns) > 1 else (v,)))) for c in combos for v in values]
        for c in combos:
            tmp = pathlib.Path(tempfile.mkdtemp())
            os.environ['PS5BP_HOME'] = str(tmp / 'home')   # per-test PS5BP_HOME (conftest _isolated_ps5bp_home)
            import io, collections
            cap = io.StringIO(); cache = {}
            class Capsys:
                def readouterr(self):
                    v = cap.getvalue(); cap.seek(0); cap.truncate()
                    return collections.namedtuple('R', 'out err')(v, '')
            def resolve(p):
                if p in cache: return cache[p]
                if p in c: v = c[p]
                elif p == 'tmp_path': v = tmp
                elif p == 'monkeypatch': v = MP()
                elif p == 'capsys': v = Capsys()
                elif p in fixtures:
                    f = fixtures[p]; v = f(**{q: resolve(q) for q in inspect.signature(f).parameters})
                    if inspect.isgenerator(v): v = next(v)
                else: v = None
                cache[p] = v; return v
            args = {p: resolve(p) for p in inspect.signature(fn).parameters}
            import contextlib
            try:
                with contextlib.redirect_stdout(cap): fn(**args)
                passed += 1
            except Exception as e:
                if type(e).__name__ == '_Skip': skipped += 1; continue
                failed += 1; print(f"FAIL {modname}.{name}{c if c else ''}: {type(e).__name__}: {str(e)[:150]}")
print(f"passed {passed}, failed {failed}, skipped {skipped}")
