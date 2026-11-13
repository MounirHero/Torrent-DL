# ps5bp 4.xx rules in PS Play (gamepresets-28, savedata-prepare) — verification
Needs: capstone 5.0.9 for Python (see ../x86flow/README.md), ps5bp source at /tmp/bk/ps5-backport-toolkit-master,
the pytest shim (/tmp/pt), llvm-mc + llvm-objcopy, /tmp/ufs/mkffpkg (tools/ffpkg/build_tools.sh).
- collect.py: runs ps5bp's own tests, saving every binary their sites() sees -> corpus/ (15 gamepresets, 11 prepare)
- ref_rows.py FILE gp|sdp BASE: ps5bp's rows; compare with `mkffpkg --bp-rules FILE gp|sdp BASE`
- fuzz.py SEED N: random functions (llvm-mc, Intel syntax) in ps5bp's synthetic games, both rules, both tools
- e2e.py SEED N: ps5bp's REAL build (rules on, target 4) vs PS Play --bp-folder 4: eboot.bin byte for byte
Results (v1.005): corpus 26/26, fuzz 390/390 (biased toward PATCH/DONE), end to end 60/60 eboot.bin identical
(22 rule edits by ps5bp, all reproduced). Every row compares status, call VA, store VA, length, immediate.

## wwise-71 + mapflex-flags
collect2.py / ref_rows2.py (`mkffpkg --bp-rules FILE ww|mf BASE`), fuzz2.py (random mov r32/m32/rip/movabs forms,
table arms, raw data; ecx writes around the 12-instruction window), e2e2.py (ps5bp's real build, target 4, rules on +
default retarget; games with ak*.prx, without it, and with the flexible-memory import).
Results: test binaries 14/14; fuzz 520/520 (418 wwise + 93 mapflex rows in the last round); end to end 60/60 identical
(80 wwise + 16 mapflex edits by ps5bp, all reproduced; the no-Wwise games untouched by both).
PS Play gating: wwise-71 at target <= 4 (ps5bp: console-tested prior needed_max 4); mapflex-flags with the retarget
(target <= 7) - ps5bp recommends it at any target, but above 7 the call still goes to the internal variant.

## savedata-mount + frostbite-8ch
savedata-mount: collect3.py (85 binaries seen by ps5bp's REAL SavedataMount.detect(), incl. 8 Unity SaveData.prx),
ref_sdm.py (detect() with a minimal context, canonical kinds R/P/D/U/O/Q/E/V/N), fuzz3.py (direct, alias, wrapper,
two-level wrapper forms; `call .Lstart - 240` reaches PLT0), e2e3.py (real build, random games + the Unity modules).
Results: detect() 85/85, fuzz 300/300, end to end 70/70 (31 edits) + Unity 8/8 (4 vector-copy edits).
frostbite-8ch: fuzz4.py builds the three proved layouts from ps5bp's own VARIANTS (pre/post, one damaged byte, bare
anchors, plain 8ch constants); collect4.py (ps5bp test binaries); e2e4.py / e2e4b.py (whole-binary refusal).
Results: scan 150/150 + test binaries 72/72; end to end 60/60; refusal 40/40 (valid layouts + one unproved anchor:
nothing edited by either tool).
