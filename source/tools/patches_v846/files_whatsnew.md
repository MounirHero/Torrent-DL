# PS Play Native GL v8.46

## The Web Panel is now an installable app
Open the console's address (shown as a QR in PS Play) in your phone or computer browser and choose
"Add to Home Screen" (or Install): the PS Play Control Center installs as a real app, full screen,
with its own icon. It opens instantly and its layout even loads while the console is asleep; live
data (downloads, files, now playing) is always fetched fresh when the console is on.

## Fix: automatic link search reads the browser
The part that reads the browser to find a download link kept only memory it could not actually use,
so it never scanned. It now reads the browser's memory the way the console allows, and the service
log records each pass - so if a link still isn't found, the log shows exactly why.
