# PS Play Native GL v9.72

## Fixed at the root
- Updated files never reached the console since v9.59 (PS Play looked for its resource pack in the wrong folder).
  This is why the Bluetooth fix did nothing. They are now unpacked at start (the progress bar shows it).
- Casting to the console from a phone (DLNA / UPnP): the "SetAVTransportURI" error is gone - the console now answers
  as a proper media renderer (it never did since v8.73).
## YouTube
- Settings page (the gear on the left): account, sign out, video quality up to 2160p, 30 or 60 fps, subtitles,
  light or dark theme, area, save to Recents, clear cache.
- Profile pictures on the top bar and in the profile chooser.
## Player
- Films that your PS5 cannot decode in real time (high-bitrate H.264, HEVC 1080p) now skip non-reference frames
  instead of decoding everything late: far fewer dropped pictures and a steadier rhythm.
## IPTV
- L2 = search: type part of a channel name and jump to the next match.
