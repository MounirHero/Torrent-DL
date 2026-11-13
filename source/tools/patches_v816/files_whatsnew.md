# PS Play Native GL v8.16

## Cheats at launch
On the Cheats page, Triangle marks a cheat to apply at every launch of its game (AUTO in the
list). When you start the game from PS Play, the cheat is applied by itself about 20 seconds
after the game starts.

## Your stats
Settings > System > Your stats: play time per game, sessions and last played (for games
launched from PS Play from now on), and the hours of video watched this month and in total.

## Last game as background
Settings > Customization > Animated background > Last game: the home shows the artwork of the
last game you launched.

## Fixes
- Return to PS Play after a game: the game's process was looked for by its Title ID, but on PS5
  a game usually runs as "eboot.bin", so the return could never trigger. It now also recognizes
  the eboot.bin that appears right after the launch.
- The watcher that does this is now built into the app (an old copy in the package can no longer
  be used by mistake) and only one copy runs at a time.
