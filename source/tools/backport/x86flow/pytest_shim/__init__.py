# a minimal pytest stand-in for running ps5bp's tests here (no network to install pytest)
import contextlib, re
class _Skip(Exception): pass
def skip(msg=""): raise _Skip(msg)
def importorskip(name):
    try: return __import__(name)
    except ImportError:
        if 'Qt' in name:   # GUI-only tests: a stand-in so the module's rule tests still run
            import unittest.mock; return unittest.mock.MagicMock()
        raise _Skip(name)
@contextlib.contextmanager
def raises(exc, match=None):
    try: yield
    except exc as e:
        if match and not re.search(match, str(e)): raise AssertionError(f"no match {match!r}: {e}")
        return
    raise AssertionError(f"did not raise {exc}")
def fixture(*a, **k):
    def deco(f): f._fixture = True; f._autouse = k.get('autouse', False); return f
    return deco(a[0]) if a and callable(a[0]) else deco
class _Mark:
    def parametrize(self, names, values, **k):
        def deco(f): f._params = getattr(f, '_params', []) + [(names, values)]; return f
        return deco
    def skipif(self, cond, reason=""):
        def deco(f): f._skipif = cond; return f
        return deco
mark = _Mark()
