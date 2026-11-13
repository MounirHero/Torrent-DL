# PS Play Native GL v9.58

- Fixed: after v9.54 PS Play could stay on the splash image. Fonts and sounds are files again, and the resources in
  the eboot are unpacked behind a start screen with a 0-100% bar (first start and after updates), which also downloads
  the YouTube components; then the app opens.
- YouTube: "Sign in (QR)" - scan the QR with the phone (or open google.com/device and type the code); signed-in
  playback avoids YouTube's "confirm you're not a bot".
