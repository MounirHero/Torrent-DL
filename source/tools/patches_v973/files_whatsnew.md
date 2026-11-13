# PS Play Native GL v9.73

## Fixed
- Casting to the console from a phone no longer crashes the app (a memory error in the web server, hit as soon as the phone
  connected).
- Stremio / web streams: films whose sound comes before the picture in the file (very common in MKV) no longer arrive late and
  drop most of their frames. The sound is now buffered separately so the picture is never held back.
- Bluetooth: reconnecting the headset after a disconnection works (it always said "no answer" before).
- Bluetooth: devices show their real name in the list (they showed "(unknown)").
