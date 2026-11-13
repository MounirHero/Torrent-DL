# PS5 backport (PS Play v1.005, PKG Matrix) — host tests of pp_backport_* in src/ppcore/pp_ufs2_src.c
CLI (tools/ffpkg/build_tools.sh -> /tmp/ufs/mkffpkg):
    mkffpkg --bp-analyze 4 GAME            # what would change (FW = 4 or 4.03)
    mkffpkg --bp-image 4 SRC OUT.ffpkg     # any source (folder, .exfat, .ffpkg, .ffpfsc) -> new backported .ffpkg
    mkffpkg --bp-folder 4 DIR ORIGINALS    # in place, originals kept
    mkffpkg --bp-undo DIR ORIGINALS
Fixtures: mkgame.py <hex of a real 0x60-byte process param> builds g_elf / g_self (the SDK's make_fself.py) / g_self5
(PS5 magic), all declaring SDK 10. idlesauce_ref.py = idlesauce's patch_file() logic (the ELF reference);
self2elf.py rebuilds an ELF from a SELF (entries -> program header offsets) to compare SELF patches.
Results (v1.005): ELF identical to idlesauce's; SELF (PS4 and PS5 magic) only the two SDK fields change and the rebuilt
ELF equals the reference; param.json only the version digits; .ffpkg from a folder and from a MkPFS .ffpfsc both extract
identical to the folder backport (ufs2_verify OK); undo restores the folder exactly; encrypted entries refused.

## v1.005 round 2: aligned with ps5bp (cherryduck, MIT) and BackPork (BestPig, GPL-3.0)
ref/ = ps5bp's own binary.py + sdk.py + pipeline.patch_param_json (MIT, LICENSE.ps5bp-MIT), run by ref_backport.py:
    python3 tools/backport/ref_backport.py GAME 4         # ps5bp's result in place, to diff against mkffpkg --bp-folder
PS Play now matches it byte for byte (5 games x targets 4 / 4.03 / 7 / 10 = 20/20): param lookup by VIRTUAL address
through PT_LOAD (ELF fallback p_offset), a SELF with any encrypted/compressed segment refused, param.json rule
(both fields -> 0xMMmm000000000000 when the top byte is higher, every occurrence), the dump's own fakelib/ untouched.
Fakelibs (src/ppcore/pp_fakelib.c): fcli.c = host CLI (fself / bps / prep); bpsenc.py = a BPS encoder using all four
actions. make_fself port == the SDK's make_fself.py (4/4 ELFs, every segment kind, PT_SCE_VERSION appended);
BPS 30/30 random patches; BackPork's real .bps parsed (patch CRC ok) and a wrong source refused (source CRC);
prepared fakelib == BPS + ps5bp SDK lowering + make_fself.py. Install: FAKELIBS=<dir> mkffpkg --bp-folder/--bp-image.

## v1.005 round 3: import retarget + tls-atexit (ps5bp) and kit fakelibs
mklibc.py <patch|done|unknown> OUT = a structurally complete libc-like module (PLT, GOT, PT_DYNAMIC, dynstr/dynsym/hash,
JMPREL, exports, module param). ref_rules.py = ps5bp's retarget_imports + tls_atexit.site() (their own code, with
dynamic.py / asm.py / nid.py from ref/core). PS Play == ps5bp in 24/24 (3 variants x ELF/SELF x targets 4/7/10/11),
outcome AND bytes. Note: a match where neither tool writes proves nothing - the outcome is compared too.
Kit fakelibs: FAKELIBS=<dir> lowers them like the game (a 4.03 kit fakelib -> 4.00 == ps5bp's lowering); the dump's own
fakelib/ stays untouched. Lesson kept: C written through a NON-raw Python string turned "\x55\x48\x89..." into raw
bytes (the tls body check never matched); every new C file was scanned for non-ASCII bytes afterwards.
