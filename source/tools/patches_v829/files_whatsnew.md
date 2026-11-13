# PS Play Native GL v8.29

## Fixes from your console logs
- **Crash in Shop > Settings.** Reading the free space used a system function whose data did not
  fit the space PS Play gave it, which damaged memory. It now gets plenty of room and its values
  are checked. The space check before downloads and the Storage panel use the same safe reading.
- **Background torrents and rest mode never started.** The old download service from v8.02 kept
  running because it was not replaced by the new one (v3). It is now replaced automatically: your
  queue continues where it was.
- **Return to PS Play after a game.** The game was looked for too late to be recognised. PS Play
  now tells the watcher which process is its own, and the watcher picks the game. If it still
  fails, the log lists the processes so it can be fixed.
- **"Missing version file", crash logs without function names.** Some files of the app could not
  be read on the console. They are now read the way the console allows.

## English everywhere
More than 330 texts that were still only in Italian are now in English: home tile descriptions,
keyboard keys, file manager, Payload Hub, Stremio, torrents, IPTV, error messages and the phone
pages.

## Hints at the bottom
Pages that wrote their button hints under the title now show them in the bar at the bottom of the
screen. Duplicate button icons inside buttons are gone. The game page now shows Square Play and
Cross Open.

## Coloured categories in the Payload Hub
Every category title has its own colour and is a bit larger.
