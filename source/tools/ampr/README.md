# AMPR LZ4 compression (LZ4 Game Compressor backend) — PS Play v1.005 b95
Sources: third_party/src/lz4gc (LZ4 Game Compressor by gameboy829, GPL-3.0-or-later: ampr-ps5/src backend, ampr-native
engine + json/toml/picosha2/LZ4 HC; drakmor's ampr_emu, GPL-3.0-or-later, whole source incl. the runtime's).
Runtime: assets/ampr/ampr-runtime.sprx, SHA-256 69e6c4d5e4f5fb83c9e01815db5861c4c75734acbf4595cafa50d4c218116d1a.

## b95: the backend runs in its own payload, like the original
Up to b94 the backend was linked into the eboot and run on a std::thread (plus ampr_backend_measure, a whole-game scan, on
the MAIN thread): PS Play closed as soon as a compression started. LZ4 Game Compressor itself is a payload built with the
ps5-payload-sdk (full libc / libc++ / libunwind). So is PS Play's helper now:
    tools/ampr/ppampr.cpp   the helper: request -> measure -> free-space check -> ampr_backend_pack_game_options -> status
    tools/ampr/build.sh     -> assets/payloads/ppampr.elf (embedded in the eboot by tools/gen_payload_blobs.py)
Protocol (/data/ps_play/ampr): request.json (PS Play) {"id","src","out","runtime","level":7,"verify":1};
status.json (helper, tmp+rename, heartbeat "hb" every 2 s) {"id","state":running|done|failed|cancelled,"phase","done",
"total","logical","required","msg","pid","hb"}; "cancel" file = stop; ampr.log = the backend's log (copied into PS Play's).
PS Play (ff_ampr_job): writes the request, sends the ELF to elfldr :9021, polls status every 300 ms; no answer in 30 s or
no heartbeat for 45 s = failed. The backend's pipeline threads get 4 MB stacks (BigThread in profile_packer.h).

## Host checks (run for b95)
    D=third_party/src/lz4gc; INC="-I$D/ampr-ps5/src -I$D/ampr-native/reference/external/ampr_emu/include \
      -I$D/ampr-native/reference/external/ampr_emu/third_party/lz4/lib -I$D/ampr-native/third_party/lz4"
    g++ -std=c++17 -fexceptions [-DAMPR_BIG_STACKS] $INC -c $D/ampr-ps5/src/ampr_backend.cpp   (both variants compile)
    g++ -std=c++17 $INC -c tools/ampr/ppampr.cpp; gcc $INC -c lz4.c lz4hc.c; g++ *.o -o ppampr -lpthread
    PPAMPR_DIR=/tmp/a ./ppampr   (with /tmp/a/request.json)  -> state done, "Complete: output verified"
    python3 $D/ampr-native/reference/external/ampr_emu/tools/ampr_pack.py unpack --index <out>/ampr_assets.index --output u
Result: 15 MB of .uasset/.ubulk -> 1.9 MB (4 lanes), every file rebuilt identical by drakmor's unpacker; eboot, sce_sys and
the original's safety list (dat, json, media, sprx...) stay loose by design.
