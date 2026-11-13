# v8.79 (b): web panel phase 2 pages (sources in webui/app.js and app.css, embedded by tools/gen_webui_v2.py):
#  - Library: Games (icon from /user/appmeta, Play starts the game on the PS5), Music (play on the PS5, "Look for music"),
#    Videos (from Recent); search on every tab.
#  - Settings: the console's sections and subpages, real switches for ON/OFF rows, < > for values, "Run on PS5" for actions;
#    live values; open subpages stay open.
#  - Shop: PS5..PS1, search, poster grid with sizes, "Load more", detail with the links and Download.
#  Tested in Chromium against a mock server in the PS5 formats (desktop 1440 and phone 390: no JS error, no overflow); real
#  clicks sent act|81, set|19|-1, set|45|1, launch|PPSA01316 and a download - the formats web_tick parses.
import os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
print('patch_v879_b_pages: ok')
