# PS Play Native GL v9.40

## Browser
- Pages load faster: the scripts and stylesheets a page needs are now downloaded all together as soon as the page
  starts arriving, instead of one after the other (wololo.net waited about 11 seconds for them).
- From v9.39:
- Faster: pages are laid out in steps of 400 elements instead of 10, so big pages appear sooner and updates made by
  scripts show up in a fraction of the time (on wololo.net an update took up to 28 seconds).
- The browser engine is rebuilt as one consistent piece again: this should remove the JavaScript errors "document is
  not defined" / "window is not defined" seen on many pages in v9.38. Added "self".
- First support for JavaScript modules (<script type="module">), used by GitHub and many modern sites.
- More memory for the page and image cache (48 MB): pages with many pictures scroll without decoding them again.
