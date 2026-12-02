# Torrent & DL

Download manager for jailbroken PS5 consoles.
Direct links, torrents and debrid accounts in one app, with downloads that keep going in the background and a web panel to send stuff from your phone or PC.

![Platform](https://img.shields.io/badge/platform-PS5-blue)
![License](https://img.shields.io/badge/license-GPL--3.0-green)

| | |
|---|---|
| ![Downloading](screenshots/01-downloading.png) | ![Search](screenshots/05-search.png) |
| ![Settings](screenshots/03-settings.png) | ![Choose files](screenshots/15-choose-files.png) |

<p>
<img src="screenshots/10-web-panel.png" alt="Web panel" width="200">
<img src="screenshots/22-web-search.png" alt="Web search" width="200">
<img src="screenshots/16-web-accounts.png" alt="Web accounts" width="200">
</p>

More in [`screenshots/`](screenshots).

## Features

### Downloads
- **Any HTTP / HTTPS link**, any file type, file host pages followed to the real file
- **Multi-connection** downloads (up to 16) with resume after pause or reboot
- **Background service**: close the app, downloads keep going
- Choose the **folder** for every download (internal, USB, extended storage) or use the defaults

### Torrents
- Torrents and magnets, **up to 5 at once**, BitTorrent v2 / hybrid supported
- Pick **which files** to download and their priority
- **Sequential** mode to watch while it downloads, or rarest first
- uTP, UPnP / NAT-PMP port opening, no upload cap

### Debrid accounts
- **Real-Debrid, AllDebrid** (sign in with a QR), **Premiumize, TorBox, Debrid-Link, Offcloud, put.io** (API key)
- Torrents downloaded on the debrid servers, then to the PS5 at full speed, even with no seeds
- Hoster links unlocked, cached results marked "Ready" in search, browse and download your cloud
- If the cloud can't take a torrent, the local engine does

### Search
- Torrents-CSV, The Pirate Bay, YTS, EZTV, NYAA built in
- Your own **Prowlarr, Jackett** or any Torznab indexer

### Web panel
- `http://<PS5 IP>:7777`, open it by scanning the QR on the PS5 (4 digit PIN)
- Paste links and magnets, upload `.torrent` or any file, search, manage the queue, accounts and settings
- Works on both phone and PC

### Extras
- Custom DNS (Cloudflare, Google, Quad9)
- Downloads go on after a network drop or a console restart
- Updates its own service when you install a new version

## Requirements

- A jailbroken PS5 with the ELF loader listening on port 9021
- **ShadowMountPlus** (or anything that mounts `.ffpkg` from `/data/homebrew`)

## Installation

1. Download `PTDL00000.ffpkg` from the [Releases](../../releases) page.
2. Copy it to `/data/homebrew/` on the PS5 (FTP is the easyest way).
3. Open **Torrent & DL** from the home screen and scan the QR to open the web panel.

Downloads go to `/data/download` (links) and `/data/torrent` (torrents) by default. Logs are in `/data/ptdl/ptdld/ptdld.log`.

> The `PTDL00000` folder here is the app without `sce_module/libc.prx`, which can't be shared. Use the `.ffpkg` from Releases.

## Building from source

The source is in [`source/`](source). You need Linux with clang 18, Python 3 with Pillow and the PS5 payload SDK with ps5-opengl and the pacbrew packages (see `source/docs/`).

```sh
cd source
make app PS5_OPENGL_PREFIX=$PWD/.deps/ps5-opengl/current HOST_CXX=clang++
bash tools/package_ptdl.sh   # output in source/dist/
```

## Credits

- **ps5-homebrew-ui** by BlackBearReloaded, UI kit
- **libtransmission**, torrent engine
- **curl, Mbed TLS, libevent, libpsl, zstd, zlib, cJSON**

App developed by **InsideMatrixDev**.

## Disclaimer

Unofficial homebrew, not affiliated with Sony Interactive Entertainment. Use it on a console you own and download only what you have the right to.

## License

GNU General Public License v3.0 (or later), see [LICENSE](LICENSE).
