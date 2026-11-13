# v8.80 (b): web panel - IPTV TV guide and Library > Photos (sources in webui/, embedded by tools/gen_webui_v2.py).
#  IPTV: under every channel what is on now and next with progress (/api/v2/epgnow, refreshed every minute); a tap opens the
#  channel's programme (/api/v2/epg, the current one highlighted) with "Watch on the PS5"; "Guide address" saves the XMLTV
#  URL through the existing POST /epg (url=). Photos: albums (/api/gallery/albums) with covers, the album's photos (/api/fs),
#  a viewer with arrows / keyboard and download. Tested in Chromium on the mock: no JS error, no overflow (1440 / 390 px).
import os, subprocess, sys
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
subprocess.run([sys.executable, os.path.join(ROOT, 'tools/gen_webui_v2.py'), ROOT], check=True, stdout=subprocess.DEVNULL)
print('patch_v880_b_pages: ok')
