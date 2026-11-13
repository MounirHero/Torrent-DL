# PS Play Native GL v8.42

## Fix: crash when a download needs the browser check
When a download needed the check in the browser, PS Play crashed about a second after opening the
browser - and then again at every start, because it reopened the browser on its own. Now:
- the link is checked in the background, so it no longer crashes or freezes the screen;
- the browser opens on its own only for downloads you start now; for older ones you get a note
  and can start them again from the Shop.

## Fix: fastest mirror
The mirror test chose a file-host page (it looked fast because the page was large). Pages are now
recognised by their content and tried only after the real file mirrors.
