# PS Play Native GL v8.30

## A flight recorder for crashes and freezes
PS Play now records, with the exact millisecond, every time it enters and leaves 280 of its
functions (pages, Shop, game page, workers, loading, panels) and every button you press.
- After a crash, crash_last.log shows the chain of functions the app was inside when it stopped,
  for every thread, and the last 400 recorded steps.
- When the screen freezes, the log says which functions the app is stuck in.
- Any frame that takes more than 100 ms writes which functions used the time.
It costs almost nothing: no text is copied while recording.

Send the logs with Settings > System > Send logs to phone after a crash or a freeze.
