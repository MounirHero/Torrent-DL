# PS Play Native GL v9.44

## Browser
- Faster again: the browser engine's log is now collected in memory and written once a second (the v9.41 change did
  not take effect on the console: every log line still cost about 15 ms).
- Diagnostics: after a web page loads, its HTML and stylesheets are saved in the logs folder (dump_*.html/.css,
  replaced at every page) so layout problems can be reproduced on a PC.
- From v9.43: modern stylesheets (@layer, @supports, :is, :where) applied.
