# PS Play Native GL v9.59

- Fixed black video / audio only (also local files), black photos in the Gallery and low-quality wallpapers: the
  resources no longer sit inside eboot.bin (they used memory the pictures need); they travel as one file, assets.pak,
  next to it - still a quick copy.
- "Download to phone" QR / link of screen recordings works (it pointed to a missing address: "not found").
- Moonlight and Remote Desktop tiles: closing their dialog goes back to the Home; the Wine tile shows only Wine and
  Back returns Home.
