# PS Play Native GL v8.77

## Fixes
- Films: no more black screen. A wrong saved position (past the end of the film) made the player jump past the
  end; the position is now checked against the film's length, and a wrong one starts the film from the beginning.
- Films: smoother playback - the video decoder now works on 6 cores (it may have been using only one, which
  made it drop frames).
- Home: the game's art is the beautiful full-screen background again; the hero no longer repeats it.

## Notifications and control center
- "Now playing" can be removed from the notifications with Square: playback stops.
- At the top of the notification panel: Volume and Brightness. Press Up from the first notification, then
  Left/Right. Brightness dims all of PS Play, films included - handy at night.
