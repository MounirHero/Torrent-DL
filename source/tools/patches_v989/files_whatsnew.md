# PS Play Native GL v9.89

- Fixed the crashes: auto-subtitles (Whisper) no longer run on YouTube/stream videos (only local files) - that was running
  the app out of memory a frame after a video started, and is also why YouTube "wouldn't play".
- Streaming/YouTube videos now fill the screen by default (Fit); Original 1:1 stays in the player's Options.
- Browser: fixed the crash on the first page (a GLib thread-pool init).
- Windows host: added diagnostics to find where it dies after getting root.
