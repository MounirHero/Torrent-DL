# PS Play Native GL v8.33

## Crash fixes
- **Shop title pages and Shop Settings.** PS Play closed on its own when opening a game page or
  the Settings tab of the Shop. Both asked the console for the free disk space, and every way of
  asking it ended the app. PS Play no longer asks: the "not enough space" warning and the free
  space lines are gone, the crashes with them.
- **Gallery, moving fast.** Big photos were decoded at full size even for small thumbnails (about
  96 MB each for a 24 MP photo) and memory ran out. Photos are now decoded at the size needed:
  1 MB for a thumbnail of the same photo. This was also the cause of an old crash in the cover
  loader seen since v7.80.
- **A phone looking for somewhere to cast.** The part of PS Play that answers it has been made
  simpler and now has a name in crash reports: if it still fails, the report says exactly where.
