# PS Play Native GL v8.62

## Fixes
- Games: starting a game used a system module that does not load on the console. PS Play now uses the
  launch function where the console really provides it.
- PKG install: a real progress bar while the console installs the game, and "Installation complete"
  when it has finished (before, the bar jumped to 100% as soon as the package was handed over).
- Daily video limit: a warning when about 5 minutes are left, and "Time is up - go take a rest!".
- Video: a new video no longer risks showing the last picture of the previous one.
