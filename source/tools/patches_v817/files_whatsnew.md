# PS Play Native GL v8.17

## TV guide
In IPTV, R2 opens the TV guide: 8 channels around the selected one, from half an hour ago to
two and a half hours ahead, with a red line on the current time. Up/Down to move, Cross to watch
the channel, Circle to close.

## Favourite channels
Square marks a channel as favourite (yellow star): favourites move to the top of the list.

## Smoother IPTV scrolling
The channel list loaded each channel logo on the interface thread, so every new logo coming into
view froze a frame. Logos now load in the background, like game covers.

## Stream proxy
On the phone page (Settings > System > Debrid accounts, or /svc) you can set an HTTP proxy for
IPTV and Stremio streams. Leave it empty to turn it off.
