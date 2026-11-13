# evoX catalogs (from evoX-CoreOS-main, user upload, 16 Oct 2026)

Kept (homebrew apps, homebrew PKGs, payloads): json/apps.json, homebrew_page.json (+ app/game/tool), pkg.json (+ pkg/),
ffpfsc.json, payloads.json and json/payloads/*.json except ps5_freeshop.json.
Fields: payloads {name, filename, url, local_path, description, version, category, checksum, source}; homebrew
{..., kind, titleid, author, source}. Developer = homebrew "author", payloads: owner of the "source" repository
(e.g. github.com/EchoStretch/kstuff -> EchoStretch), not the nexgen999 mirror that hosts the files.

EXCLUDED on purpose - not in PS Play:
- json/pegasus-dl/* (dlps, pfs, pippo, blackbox_catalog: 3800+ commercial games such as Cyberpunk 2077, Elden Ring
  Nightreign, Persona 5 Royal) - piracy.
- json/payloads/ps5_freeshop.json (Pegasus-Dl and ps5shopappkg: front-ends for those game catalogs).
- old_*.json (superseded) and alt-json/.

Live source for auto-update: files are served from https://nexgen999.github.io/evoX-CoreOS/ (GitHub Pages); the github.com
repository page answered 404 on 16 Oct 2026 - the JSON URLs must be confirmed before shipping the auto-update.

## In PS Play (v9.11-v9.12)
- homebrew_page.json -> assets/evox/homebrew_page.json (Shop "Homebrew evoX", ZIPs into /data/homebrew).
- pkg.json -> assets/evox/pkg.json FILTERED (8 of 15, Shop "Homebrew evoX PKG"). Left out: FPKGi, PS5-Shop-Appkg,
  PS5Library (game stores/installers), Paprium, Killer Instinct arcade EmuPack, God of War Betrayal port, Mario Kart 64
  port (commercial game content). The list is in tools/patches_v912/patch_v912_c_evox_pkg.py (EXCLUDE).
