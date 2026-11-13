# PS Play Native GL v8.54

## Plugins
PS Play now runs catalog plugins written in Lua: small scripts that list videos, channels or
podcasts from a website, like Kodi or Stremio add-ons. Settings > System > Plugins shows them;
Cross opens a plugin, Cross on an item plays it (or opens its folder), Circle goes back.

Plugins live in /data/ps_play/plugins/<name>/main.lua. An example plugin is created the first time:
open it to see how it works, copy its folder to make your own. Plugins can read web pages and JSON,
but cannot touch your files or run commands, and one that runs too long is stopped.

## Also
Long lists in the panels (plugins, themes, storage) now scroll with the selection.
