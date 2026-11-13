# PS Play Native GL v9.70

- Stremio links (pixeldrain, FSL...): played again with the player's own network code (sound back, smooth); the
  libcurl reader is used only when a link cannot be opened that way.
- YouTube: fix for the second video stopping on its first picture.
- News panel: picture of the story, long titles on more lines, text wrapped; scrolling and Circle act on the panel,
  not on the page behind it.
- Interface volume starts at half (5).
- YouTube videos with many dubbed languages (they took 45-75 s to open and froze on the first picture) now open in a
  few seconds: only the original audio is loaded.
- If a film's audio does not start, the picture no longer freezes: it plays and the log says why. Heavy TrueHD/DTS
  tracks are skipped in favour of a lighter one of the same language when available.
