# PS Play Native GL v9.13

## Browser
- Fixed "Unable to initialise the font system": the browser files are now copied to /data/ps_play/browser the first
  time, because on the console NetSurf could not see the app folders (it also failed to load its messages).

## Payload Hub
- Each payload in the store now starts with the developer picture, with the name under it.

## Shop
- "Homebrew Repository" removed: it repeated the Payload Hub catalog.

## Diagnostics
- Slow frames in the log now say how long went to logic, drawing and GPU/system.
