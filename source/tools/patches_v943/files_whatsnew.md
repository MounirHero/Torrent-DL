# PS Play Native GL v9.43

## Browser
- Modern stylesheets are no longer thrown away: rules inside @layer and @supports blocks and selectors written with
  :is() / :where() now apply (GitHub and many recent sites keep most of their design there - pages came out unstyled).
- The browser thread is moved off the core used by PS Play's drawing when that core is shared (the logs showed the
  engine advancing one small step per frame); the log reports the CPU masks.
- From v9.42: hidden page parts stay hidden. v9.41: faster engine log, import maps.
