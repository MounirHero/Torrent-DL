# ppcast — Chromecast (Google Cast) receiver for PS Play — FALLBACK, EXPERIMENTAL

A **separate** ELF (like ppadb / ppairplay) that would let the Cast button in Chrome and in some Android apps mirror to
PS Play as a Google Cast receiver. PS Play starts it through elfldr when the DLNA page begins its SSDP scan, and asks /
stops it on `127.0.0.1:2156` (PING / STOP), so it is never started twice and no non-PS Play code runs in PS Play's eboot.

## Why it is a fallback, not a first choice
The Google Cast protocol is proprietary and a sender **authenticates** the receiver: it expects the receiver to sign a
challenge with a certificate issued by Google, which only registered manufacturers get. Shanocast (rgerganov,
github.com/rgerganov/shanocast) gets around this: Chrome's Openscreen sets `enforce_nonce_checking = false`, so a
response signed with a certificate lifted from the commercial **AirReceiver** app is accepted. This works today but:
- it depends on keys that are not ours and that Google can invalidate at any time — the receiver can stop working without
  notice, which is exactly why this is a *fallback* behind DLNA / AirPlay / YouTube-DIAL / FCast;
- it needs the full **Openscreen** cast stack (BSD-licensed) plus TLS and the protobuf cast channel, a large build that
  has to be ported to the PS5 clang toolchain.

## Design (to implement)
1. **Discovery:** advertise `_googlecast._tcp` over mDNS (Bonjour). PS Play has no mDNS of its own; reuse the Bonjour the
   AirPlay ELF (ppairplay) already runs, or add a small mDNS responder here.
2. **Auth:** the Shanocast trick — a self-signed TLS server, answering `AuthChallenge` on
   `urn:x-cast:com.google.cast.tp.deviceauth` with a response signed by the AirReceiver-derived `client_auth_certificate`
   (shipped with the ELF, GPL/той license permitting), nonce omitted.
3. **Cast channel:** the protobuf message bus (`CONNECT`, `GET_STATUS`, `LAUNCH` of the mirroring receiver).
4. **Mirror:** receive the H.264/VP8 frames and forward raw to PS Play on `127.0.0.1:2155`, like ppairplay's video.
5. **Control:** PING / STOP on `127.0.0.1:2156`.

## Status (b51) - BUILT and host-verified
`src/chromecast.c` implements the receiver WITHOUT the Openscreen stack: a hand-written CastV2 protobuf codec, an mDNS
responder for `_googlecast._tcp`, a TLS 1.2 server, the connection / heartbeat / deviceauth / receiver namespaces,
LAUNCH of the mirroring app, Cast Streaming OFFER/ANSWER, and an RTP depacketizer (AES-128-CTR per frame, NAL
reassembly) that forwards Annex-B H.264 to PS Play on 2155, state to 2157. Built into ppcast.elf with
`-DPPCAST_CHROMECAST`; compiles for the PS5 and links.

Host tests (tools/ppcastbridge/tests, against the real compiled receiver): CastMessage encoding byte-identical to
python-protobuf; AES-CTR byte-identical for several frame ids; the device-auth signature VERIFIES as a Cast sender
checks it (SHA1 and SHA256); a full sender run negotiates and streams real H.264 that ffmpeg decodes (25 frames,
640x360); the 2157 state lines (CONNECTED / CODEC / BYE) arrive.

### The operator-supplied certificate (device auth)
The receiver loads, and does NOT ship:
  /data/ps_play/cast/auth.crt  - the client-auth certificate chain (leaf first; PEM), which must CHAIN TO GOOGLE'S CAST
                                 ROOT for a real sender to accept it (the Shanocast / AirReceiver-derived certificate)
  /data/ps_play/cast/auth.key  - its private key (PEM)
  /data/ps_play/cast/tls.crt / tls.key - the TLS pair (any self-signed; generated on first run if absent)
Without auth.crt/auth.key the receiver still advertises and does TLS, but a sender that enforces auth refuses. What the
operator puts there, and the right to use it, is the operator's responsibility; this code sources nothing.

### What only a console shows
mDNS discovery by a phone / Chrome on the LAN, and the real sender's Google-root check of auth.crt. The RTP path handles
Chrome tab/desktop mirroring; Android "cast a video" that LAUNCHes a playback app (not mirroring) sends no stream here
by design - use DLNA / FCast / YouTube-DIAL for those.
