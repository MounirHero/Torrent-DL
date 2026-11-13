# PS Play Native GL v8.14

## PS Play on your phone
Settings > System > Phone app shows a QR code. Scan it and the phone opens a PS Play page with:
- **Remote**: D-pad, Cross, Circle, Square, Triangle, L1/R1/L2/R2 and Options.
- **Keyboard**: what you type goes straight into PS Play's keyboard (links, passwords, searches).
  With no keyboard open, the text waits and fills the next one.
- **Now playing**: the title and position of what plays on the console, and "Continue on this
  phone" to keep watching from the same second.
- **Alerts**: download finished, install started, torrent complete, with a vibration, while the
  page is open.
Add the page to your home screen to keep it like an app.

## Fixes
The WebUI already had a remote page, but the app never read the buttons it sent: it did nothing.
Now it works, and the phone page uses it too.

## For PS5Tool
The phone features use a small API (remote, keyboard, now playing, alerts), documented in
docs/psplay/PHONE_API.md, so PS5Tool can offer the same things.
