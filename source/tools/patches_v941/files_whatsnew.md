# PS Play Native GL v9.41

## Browser
- Much faster: the browser engine wrote its log to the console storage one line at a time, about 15 ms per line,
  thousands of lines per page (GitHub: roughly 25 seconds of a load were spent writing the log). The log is now
  written in blocks once a second.
- JavaScript modules that use import maps now load (GitHub's "react" and other named imports).
- From v9.40: scripts and stylesheets downloaded together. v9.39: faster layout, rebuilt engine, 48 MB cache.
