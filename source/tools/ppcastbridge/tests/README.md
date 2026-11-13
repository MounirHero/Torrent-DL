# ppcast Chromecast receiver - host tests (b51)

Built and verified on the host (Linux, OpenSSL + python `cryptography`/`protobuf`), against the real receiver compiled
from `../src/chromecast.c`:

- `castmsg.proto` - the CastV2 messages, compiled with `python -m grpc_tools.protoc` to a reference.
- `chan_test.py` - a TLS Cast sender: device-auth (signature over our TLS cert VERIFIES as a sender does, SHA1 + SHA256),
  CONNECT, heartbeat PONG, LAUNCH -> RECEIVER_STATUS with the mirroring app, OFFER -> ANSWER with a udpPort.
- `drive.py` - the full path: negotiate, then real Cast RTP (AES-128-CTR per frame, length-prefixed NALs, fragmented)
  from an H.264 clip -> the receiver decrypts, reassembles, writes Annex-B to 2155; ffmpeg decodes 25 frames, 640x360.
- `statesrv.py` - stands in for PS Play's 2157 listener; confirms CONNECTED / CODEC / BYE arrive.

All pieces verified byte-exact where a reference exists (CastMessage encoding, AES-CTR, auth signature).
The parts only a real console shows: mDNS discovery by a phone/Chrome on the LAN, and a real sender's Google-root check
of the operator-supplied auth.crt.
