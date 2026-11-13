# PS Play Native GL v9.82

- Browser: Northstar now shows its pages (its engine was fine; PS Play read its answers backwards).
- Windows: a program now really starts. The console only runs a title's eboot.bin, so the Windows host is now inside
  PS Play's own eboot.bin (as in prospero-win): PS Play restarts itself into the program and comes back after.
  eboot_safe.bin is PS Play as before: rename it to eboot.bin if this eboot.bin does not start.
- Home layouts closer to the originals: PS3 with its own categories (Settings, Photo, Music, Video, TV, Game, Network,
  PlayStation Store); PS4 and Switch with one row of everything (Switch with its round buttons underneath); Xbox with
  stacked rows instead of section pills.
