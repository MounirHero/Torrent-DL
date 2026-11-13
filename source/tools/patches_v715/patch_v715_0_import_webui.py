# v7.15: importa INVARIATO dall'ELF PS Play 3.0 il WebUI completo (porta 2124):
#   net/pp_webui.c (server, 67 endpoint /api), pagine incorporate (webui_index/style/appjs),
#   QR, logo, catalogo Pegasus e gli header da cui dipende -> src/ppcore
# pp_bt_download.h e' una copia identica di src/vendor/ppbt (include relativo di pp_webui.c).
import hashlib, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
ELF = os.environ.get('ELF_ROOT', '/mnt/agents/work/bbr/psplay-elf')
FILES = [
    ('net/pp_webui.c', 'src/ppcore/pp_webui.c', 'f467dc28fe717459009e82d9d058c1e4c744322620ec5263bae501964160a773'),
    ('net/pp_webui.h', 'src/ppcore/pp_webui.h', '5820f2eb7a8e5006b0d6e78e03c5663e1a566d0b84538250fc395c430c1b4f36'),
    ('net/pp_sysbrowser.h', 'src/ppcore/pp_sysbrowser.h', 'e022431b0ba7f8e6c053a8c8b6ff0f22b5b1eeda51d70679fc40dd9dd48af166'),
    ('net/pp_logo_data.h', 'src/ppcore/pp_logo_data.h', '6dc1f472eee47c66e49eac5b51860d0b2f47999ea3ebb898c82f948e5bcd36ea'),
    ('net/qr_lib.h', 'src/ppcore/qr_lib.h', '6bdf8e7ea465156a1a8d211e3a2b604dd4da13800a98897f0bed7d4e5c1d5231'),
    ('net/pp_pegasus_catalog.h', 'src/ppcore/pp_pegasus_catalog.h', 'c271c6760ce280be7c81534a10c9d5bc2618dbf21e718f450df7c4e8f4bf71c6'),
    ('net/webui_index.h', 'src/ppcore/webui_index.h', '186a3d1f691182f1cffc069a012faad0a135e393fcb410b89aed43c323fc228a'),
    ('net/webui_style.h', 'src/ppcore/webui_style.h', 'de0d48c72475678d76a268dc1739ed47463d2268a6f43c00b98aa6a5d3e12cba'),
    ('net/webui_appjs.h', 'src/ppcore/webui_appjs.h', '2b975df541aa3de1644e1a10a2bacba0ae384f8f9b09b2db98cb65eb1dcf5d18'),
    ('net/pp_cfproxy.h', 'src/ppcore/pp_cfproxy.h', '3e3ebe1b99f87a4a677df58f2452a3085f4e3ef8c500b9484d9bbf839bddbb2c'),
    ('net/pp_capture.h', 'src/ppcore/pp_capture.h', 'ce44f7d347cd1348feba91b2df3d6b826e16e5fee455c029a2e5c4e17515f6e1'),
    ('net/pp_bt_download.h', 'src/ppcore/pp_bt_download.h', 'a192d2bdb7961b18cfead3214b6c74f858da14b97a3a5c7d5b916461b3f2d999'),
    ('include/pp_sponsorblock.h', 'src/ppcore/pp_sponsorblock.h', '8c5a2ff1547945095be7cb46fe7f13daf5c64903710388b97ff48eab02b7d470'),
    ('services/include/ppsvc.h', 'src/ppcore/ppsvc.h', 'a23f9efa536285b170cd63f19894ea4ed6680ea18dcdf8eb692294fb82396e23'),
    ('services/include/ppsvc_store.h', 'src/ppcore/ppsvc_store.h', 'dc4131b8da5214afd51d773634e1a1591fd05c74ea7ddcde8bac15fbb9172417'),
]
for src, dst, sha in FILES:
    data = open(os.path.join(ELF, src), 'rb').read()
    assert hashlib.sha256(data).hexdigest() == sha, src
    out = os.path.join(ROOT, dst)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, 'wb').write(data)
print('patch_v715_0_import: %d file' % len(FILES))
