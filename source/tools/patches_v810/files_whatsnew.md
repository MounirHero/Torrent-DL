# PS Play Native GL v8.10

## Readable crash logs
The crash log's backtrace was always empty: the check for "is this address in PS Play's code"
needed a non-zero image base, but the app is linked at a fixed address (base 0), so every
address was rejected. Fixed. A stack scan now also lists the callers when a crash happens
inside a system library, and on the next start the addresses are translated into function
names (new "-- functions --" section in crash_last.log, from the new assets/symbols.txt).

## Send logs to phone
Settings > System > "Send logs to phone" shows a QR code. Scan it and the phone downloads
every log in one file, psplay-logs.tar.

## Installation check
At start, PS Play checks that its files all come from this same version and have the expected
size. If some are missing or old (for example after copying only part of the folder), a panel
explains it and asks you to copy the whole PSPL47000 folder again.

## What's new
The first start after an update shows this screen once.

## Scene news
Settings > System > "Scene news": the latest headlines from Wololo. Cross opens the article in
the system browser.

## Settings can't drift out of line anymore
The build now checks that the settings tables agree and refuses to build if one row would
control another one: the bug behind "one setting moves another" can't come back unnoticed.
