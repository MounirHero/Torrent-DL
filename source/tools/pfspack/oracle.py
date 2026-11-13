# MkPFS's own pack-file path with the clock fixed: prints the resolved build parameters, writes the image
import sys, time, json
sys.path.insert(0, '/tmp/mkpfs/MkPFS-main')
NOW = int(sys.argv[3]) if len(sys.argv) > 3 else 1700000000
import mkpfs.pfs as pfs, mkpfs.cli as cli
time.time = lambda: float(NOW)
orig = cli.build_pfs_stream_single_file
def spy(**kw):
    print('PARAMS ' + json.dumps({k: (str(v) if not isinstance(v, (int, bool, type(None))) else v) for k, v in kw.items()}), flush=True)
    return orig(**kw)
cli.build_pfs_stream_single_file = spy
extra = sys.argv[4:] if len(sys.argv) > 4 else []
sys.argv = ['mkpfs', 'pack', 'file', '--compression-backend', 'zlib', '--cpu-count', '1', *extra, sys.argv[1], sys.argv[2]]
from mkpfs.cli import cli_mkpfs_main
rc = cli_mkpfs_main()
