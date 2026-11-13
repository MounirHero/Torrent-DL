# ppcast — the "cast to PS5" receiver bridge for PS Play

ONE separate program (GPL-3.0; the UxPlay AirPlay library it carries is GPL/LGPL) that runs every cast receiver whose
code cannot live in PS Play's own non-GPL eboot. PS Play starts it through elfldr when the DLNA page opens, exactly like
ppadb, and finds / stops it on `127.0.0.1:2153` (PING / STOP). It never runs twice.

## Receivers inside it
- **AirPlay** (iPhone / iPad / Mac screen mirroring) — `src/airplay.c`, built on UxPlay (`uxplay_lib/`). Advertises
  "PS5 (PS Play)" over Bonjour, pairs with a PIN, forwards the H.264 mirror to PS Play on `127.0.0.1:2151`, PIN / state
  on `:2152`. **Working** (needs device testing).
- **Chromecast** (Google Cast) — the Shanocast approach, see `CHROMECAST_PLAN.md`. **Not built yet**: compile with
  `-DPPCAST_CHROMECAST` once `src/chromecast.c` (the Openscreen port) exists; it would forward to PS Play on `:2155` /
  `:2157`. Until then the bridge runs AirPlay only.

PS Play's side: `ap_*` (AirPlay) and `pc_*` (Chromecast) in `psplay.cpp`, both started with the DLNA page. Both ask
`ppcast.elf` on `:2153`; the AirPlay path is live, the Chromecast path lights up only once the ELF is built with the
Chromecast module.

## Build
`git clone --depth 1 https://github.com/libimobiledevice/libplist tools/ppcastbridge/libplist`  (LGPL-2.1, once)
`PS5_PAYLOAD_SDK=… bash tools/ppcastbridge/build.sh /tmp/ppcast_build`
The script stops with a clear message if libplist or the crypto libs are missing. libcrypto / libssl are already in the
pacbrew sysroot PS Play uses.

## Status
AirPlay audio (AAC-ELD) is not wired yet — video mirror and PIN first. Chromecast needs the Openscreen port, a dedicated
session. Test DLNA / AirPlay / YouTube-DIAL / FCast first.
