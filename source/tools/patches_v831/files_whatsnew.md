# PS Play Native GL v8.31

## Every crash, together
PS Play already kept every crash in logs/crash.log. Now:
- at every start it writes logs/crash_summary.txt: all crashes one per line (date, version, kind
  of crash, thread, page, last button, function it happened in) and the crashes grouped by cause,
  most frequent first - so a common cause stands out at once;
- the function names found at the next start are added to the history too, not only to the last
  crash;
- the history is kept even when it grows (over 8 MB it moves to crash.old.log, still summarised).
Trigger the crashes you can, then send the logs once: everything is in there.

## Clearer crash reports
Every background task now has a name, so a crash says which one it happened in (some showed
only "?"). The flight recorder now keeps each thread's steps separate.
