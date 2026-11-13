# PS Play Native GL v8.99

## Fixed: crashes
- The video player no longer closes PS Play when a video starts (Gallery, IPTV, Stremio): the decoder used far too
  much memory since v8.77.
- Voice commands no longer close PS Play: if the Whisper model is too big for the memory left, PS Play says so and
  suggests ggml-tiny.bin instead.
- PS Play uses memory better when it runs low, instead of closing.

## Fixed: the controller after a game
- When PS Play opens again after you close a game, it now finds your user even when it was started by the system,
  so the controller, the keyboard and the microphone work.

## Fixed
- Your PS5 avatar shows on the home again.
