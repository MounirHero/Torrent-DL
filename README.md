# Torrent & DL

Direct downloads and torrents for the PS5, in their own app. Downloads keep going in the background, and you can add links, magnets, `.torrent` files and any other file from your phone or PC.

| | |
|---|---|
| Title ID | `PTDL00000` |
| Version | 1.0 beta |
| Files | to the folder you choose for each download, or by default links to `/data/download`, torrents and magnets to `/data/torrent` |
| Web panel | `http://<PS5 address>:7777`, protected by a 4-digit PIN |

> **Beta.** Still being tested on a real console. Expect rough edges and please report what you find.

## Screenshots

The app's own on-screen interface, drawn by its OpenGL UI kit (the same UI code the console runs, rendered off-screen), and the web panel as a phone shows it. What they show comes from the real download service at work on a PC, with invented files and sites.

| Downloading: a torrent, with its pieces, peers and files | Downloading: a direct link |
|---|---|
| ![Downloading](screenshots/01-downloading.png) | ![A direct link](screenshots/04-link-panel.png) |
| **A torrent your cloud account is downloading** | **Connecting a cloud account with a QR** |
| ![Cloud job](screenshots/12-cloud-job.png) | ![Connect an account](screenshots/13-connect-account.png) |
| **Your cloud's files** | **Choosing a torrent's files and their priority** |
| ![Cloud files](screenshots/14-cloud-files.png) | ![Choose files](screenshots/15-choose-files.png) |
| **Completed** | **Settings: general, torrents, cloud accounts, search sources** |
| ![Completed](screenshots/02-completed.png) | ![Settings](screenshots/03-settings.png) |
| **Search (results your cloud already has are marked)** | **Add from phone or PC (QR)** |
| ![Search](screenshots/05-search.png) | ![QR panel](screenshots/06-qr-panel.png) |
| **Options** | **Choosing where a download goes** |
| ![Options](screenshots/07-options.png) | ![Choose the folder](screenshots/08-choose-folder.png) |
| **Places and recent folders** | **Web panel on a phone: the queue, choosing a torrent's files** |
| ![Places](screenshots/09-folder-places.png) | <img src="screenshots/10-web-panel.png" alt="Web panel" width="220"> <img src="screenshots/11-panel-files.png" alt="Choosing a torrent's files in the web panel" width="220"> |
| **Web panel: cloud accounts** | **Web panel: an API key, from the PS5's QR** |
| <img src="screenshots/16-web-accounts.png" alt="Cloud accounts in the web panel" width="220"> | <img src="screenshots/17-web-key.png" alt="Pasting an API key" width="220"> |
| **Web panel on a PC** | |
| ![Web panel on a PC](screenshots/18-web-desktop.png) | |

All screenshots are in [`screenshots/`](screenshots).

## Features

- **Direct links of any kind**: HTTP and HTTPS downloads of any file type. What a link is, is decided by what the server answers and not by the extension in its address; file-host pages the engine can resolve are followed to the file.
- **Torrents and magnet links**, with up to 3 torrents active at once. `.torrent` files in the newer BitTorrent v2 hybrid format open too, and a link to a `.torrent` file (or an indexer's download link) starts the torrent instead of just saving the file.
- **You choose where each download goes**: before a download starts, a folder picker opens on the PS5 (console storage, USB drives, extended storage, the folders used last, and new folders). The web panel asks the same before anything you send is downloaded. It can be switched off (the panel then has a "Save to" choice), and the default folders changed, in Settings.
- **Background downloads**: the work is done by `ptdld`, the app's own background service. Close the app and the downloads continue; open it again and you find them where they are.
- **Faster downloads**: a big file from a server that allows it comes down over several connections at once (8 by default, up to 16, in Settings); torrents use uTP as well as TCP, keep up to 200 peers each, upload without a cap, and the torrent port (51413) is opened on the router by itself when the router allows it (UPnP or NAT-PMP; Settings shows whether it worked). Up to 5 torrents at once.
- **Cloud accounts (debrid services)**: Real-Debrid, AllDebrid, Premiumize, TorBox, Debrid-Link, Offcloud and put.io. A connected account downloads torrents on its own servers, even with no seeds near you, then each file comes to the PS5 as a direct link at full speed; links to file hosters are unlocked by it; search results it already has are marked "Ready"; and its cloud can be browsed and downloaded from. Real-Debrid and AllDebrid sign in with a QR on the PS5 (scan, approve, done); the others with their API key, pasted in the web panel the PS5's QR opens. If the cloud cannot take a torrent, the console's own torrent engine downloads it.
- **A full torrent engine**: choose which files of a torrent to download and how urgent each is (skip, low, normal, high), optionally before it starts; pieces in order, to watch a video while it downloads, or the rarest first (the default, fastest).
- **DNS of your choice**: Cloudflare (default), Google, Quad9 or the network's own, for trackers and sites that some providers' DNS does not answer for. If the chosen one does not answer, the network's own is used.
- **Downloads that go on by themselves**: after a restart of the service, of the app or of the console (open the app once, and it starts the service again), what was coming down goes on from where it was, links and torrents alike, and what you paused stays paused. When the network drops, downloads wait ("No network") and go on as soon as it is back; a server that stops answering is tried again every minute.
- **Web panel for phone and PC**, laid out for each: tabs on a PC, a bottom bar on a phone, every download a card with large buttons. Scan the QR code on the PS5, then paste a link or a magnet, send `.torrent` files or **any other file of any size** (it is copied to `/data/download`), follow the queue live, pause, resume, remove and change the settings.
- **Search** with five built-in sources (Torrents-CSV, The Pirate Bay, YTS, EZTV, NYAA) and, if you run them, your own **Prowlarr**, **Jackett** or other Torznab indexers. Every source can be switched on or off, from the PS5 and from the web panel.
- **Updates itself**: a new build of the app replaces the service of the old one on its own, and the downloads that were running go on from where they were.
- **One screen for everything**: what is coming down (links and torrents together) on the left, and beside it a panel that is always open on the selected download: speed down and up, time left and time spent so far, size and amount downloaded, peers, ratio, the torrent's pieces as a map, its fastest peers with their speed, and its files. The speeds are measured from the data that actually arrives, and the free space is the console storage's own.
- **Settings**: simultaneous downloads (1 to 5, default 3), active torrents at once (1 to 3), total speed limit.

## Requirements

- A jailbroken PS5 with an **ELF loader listening on port 9021**. The app uses it to launch the background service, and to replace it after an update of the app.
- A way to install `.ffpkg` images, for example **ShadowMountPlus**, which mounts the images it finds in `/data/homebrew`.

## Installation

1. Download `PTDL00000.ffpkg` from the [Releases](../../releases) page.
2. Copy it to **`/data/homebrew/`** on the PS5, for example over FTP.
3. ShadowMountPlus mounts it and **Torrent & DL** appears on the Home screen.

The `PTDL00000` folder in this repository is the same app as a folder, except for `sce_module/libc.prx`, which is not stored here. It is inside the release image, and `PTDL00000/sce_module/README.txt` explains where to get it.

## First start

1. Open **Torrent & DL**. If the background service is not running, the app starts it through the ELF loader. This takes a few seconds.
2. The queue screen shows a **QR code**, the panel address (`<PS5 address>:7777`) and a **4-digit PIN**.
3. Scan the QR code with your phone. The panel opens already unlocked: the link carries the PIN and the browser remembers it.

On a PC, open `http://<PS5 address>:7777` and type the PIN.

## Controls

The left stick and the D-pad move the selection everywhere.

| Screen | Button | Action |
|---|---|---|
| Everywhere | L1 / R1 | Change tab or filter |
| | ○ | Back / close |
| | Touchpad | Show the QR code full screen, with address and PIN |
| Downloading / Completed | △ | Pause or resume the selected download |
| | ✕ | What can be done with it (the Options menu) |
| | □ | Search |
| | OPTIONS | Options menu |
| Search | ✕ | Download now (first choose the folder, if asked) |
| | △ | Later: added to the queue, paused |
| | □ | New search (on-screen keyboard) |
| | L1 / R1 | All, torrents, direct links |
| Options menu | ✕ | Choose |
| | ← / → | Change a value |
| Folder picker | ✕ | Open a folder, or download here |
| | △ | Up one folder; from a drive, the places and recent folders |
| | □ | New folder (on-screen keyboard) |
| | ○ | Cancel |
| Settings | ← / → | Change a value, switch a search source or a cloud account on or off |
| | ✕ | Switch an option; change a default folder; connect or manage a cloud account |
| | L2 / R2 | A page up or down |
| Cloud account | ✕ | Your files / use it / sign out; while connecting, △ asks for a new code |
| Your cloud's files | ✕ | Open a torrent or folder; download a file |
| | □ | Download all of a torrent or folder |
| Choosing files | ✕ | A file in or out |
| | ← / → | Its priority: skip, low, normal, high |
| | □ | All or none |
| | OPTIONS | Pieces in order on or off |
| | △ | Start (a torrent waiting for its files) |
| | OPTIONS | Remove a source you added |
| Full-screen QR | △ | New PIN: other devices must type it again |

The app has three tabs: **Downloading** (direct links and torrents together), **Completed** and **Settings**. The details of the selected download are always on the right of the list.

The **OPTIONS** menu has two parts. For the selected download: pause or resume, retry, remove from the list (the file stays), delete with the file; for a torrent also choose its files and pieces in order; for a torrent in the cloud, download it as a torrent instead. For all downloads: simultaneous downloads, active torrents at once, total speed limit, restart the download service (what was coming down, links and torrents, goes on in the new one).

## Web panel

Open `http://<PS5 address>:7777` on any device on the same network.

- **Download**: paste a link or a magnet and press Download. An address without `https://` and a bare info-hash are understood too. A link to a `.torrent` file starts the torrent.
- **Files**: tap the drop area or drag files onto it. `.torrent` files start as torrents; any other file, whatever its type and size, is copied to the PS5 and listed with the finished downloads.
- **Upload rows**: every file sent gets a row with its progress; for a `.torrent` the row then says "Torrent started" and the folder, or why it did not start.
- **Where should it go?**: with "Ask where to save each download" on, the panel asks before each link, search result or file (once for a group of files): the default folders, the console's storage, a USB drive or extended storage, a recent folder, or a new one. With it off, **Save to** keeps one choice, which your browser remembers.
- **Search**: type some words and press Search, then Send to PS5 on a result.
- **On the PS5 now**: the live queue, with pause, resume and remove, and Clear finished.
- **Cloud accounts**: connect, manage and browse your debrid accounts. Opened from the QR on the PS5, the panel goes straight to the account to connect.
- **Files** of a torrent: in or out, priority, pieces in order, and Start for one waiting for its files.
- **Settings**: simultaneous downloads, active torrents, speed limit, whether to ask where each download goes, the two default folders, the torrent and cloud options, your Prowlarr and Jackett, and the search sources.

## Search sources

Search works as it is, with five built-in sources: **Torrents-CSV**, **The Pirate Bay**, **YTS**, **EZTV** and **NYAA**. Switch each one on or off under **Settings** on the PS5 (← / →), or under **Search sources** in the web panel.

To add the indexers you run yourself:

1. Open the web panel, then **Settings**.
2. Fill in the address and the API key of your Prowlarr (for example `http://192.168.1.10:9696`) or Jackett (for example `http://192.168.1.10:9117`), or both, and press **Save**. Any other Torznab source goes under **Add a source**: a name, its address (or a full URL with `{q}` for the search text and `{key}` for the key) and, if it needs one, the API key.
3. Search from the PS5 (□) or from the panel. The results of every source that is on come together, sorted by seeds.

The API keys stay on the PS5, in `/data/ptdl/ptdld/settings.txt`. The panel only shows whether a key is saved.

## Folders and files

| Path | What it holds |
|---|---|
| `/data/download` | Direct downloads, unless you choose another folder (the default can be changed) |
| `/data/torrent` | Torrent and magnet downloads, unless you choose another folder (the default can be changed) |
| Any folder you choose | In `/data`, on a USB drive (`/mnt/usb0`…) or on extended storage (`/mnt/ext0`…); nothing else is accepted |
| `/data/ptdl/ptdld` | The service: `settings.txt`, `pin.txt`, `ptdld.log`, `accounts.txt` (cloud account keys, readable only by the service), `cloud_jobs.txt`, `incoming/` (uploaded `.torrent` files), `bt/` (torrent engine state) |
| `/data/ptdl` | The app's own data |

Torrent & DL shares a few things with **PS Play**, in `/data/ps_play`: the certificate bundle, the download time window and the engine log. Its settings, PIN, log, download list, cloud accounts and torrent state are its own; the first time it starts, it takes the Real-Debrid, AllDebrid, Premiumize and TorBox keys PS Play already has, once.

## Ports

| Port | Used for |
|---|---|
| 7777 | Web panel (local network) |
| 7778 | The app talking to the service (console only) |
| 9021 | ELF loader, used to start the service and to replace it after an update |

None of them clash with PS Play (2124 web panel, 2126 download service).

## Troubleshooting

- **"The download service is not running"**: the ELF loader on port 9021 is not running. Start it, then reopen the app.
- **The panel does not open**: the phone or PC must be on the same network as the PS5. Check the address on the QR card. After the PS5 changes network (from Wi-Fi to a phone's hotspot, say) the service opens the panel again on the new address by itself within a few seconds; if it still refuses, use OPTIONS > Restart the download service.
- **"Wrong PIN"**: press the touchpad on the PS5 to see the current PIN. △ there makes a new one.
- **The search finds nothing**: check that at least one source is on (Settings on the PS5, or Search sources in the panel).
- **"Service update waits for the torrents to finish"**: a new build of the app found the service of the old one still running, with a torrent that is not finished. It goes on using it and replaces it by itself as soon as the torrents are finished or removed.
- **"Old download service in use: no ELF loader on port 9021"**: the same, but the ELF loader is not running, so the new service could not be started. Start the loader, then reopen the app.
- **"Torrent not started"** after sending a `.torrent`: the reason follows on the same row (usually a damaged file). Hybrid v1/v2 torrents need this build or a later one.
- **Logs**: `/data/ptdl/ptdld/ptdld.log`.

## Known limitations of this beta

- At most 3 torrents at once (the engine has 3 slots).
- No scheduled downloads and no choice of single files inside a torrent yet.
- Prowlarr, Jackett and your own sources can be set only from the web panel.
- Links are HTTP and HTTPS only (no `ftp://`).
- The screenshots above are off-screen renders of the app's own interface, not photos of a console.

## Source code and building

The full source is in [`source/`](source) and is released under the **GPL-3.0-or-later** ([`LICENSE`](LICENSE)). It is the PS Play source tree: PS Play, Torrent & DL and PYMS are built as **one executable**, and the title in each app's `param.json` decides which app starts.

| Path | What it is |
|---|---|
| `source/src/concepts/torrentdl.cpp` | Torrent & DL itself |
| `source/src/concepts/registry.cpp` | Which app starts, from the title ID |
| `source/src/psplay/` | The modules shared with PS Play: network, YouTube, player, covers |
| `source/apps/ptdl/sce_sys/` | Torrent & DL's `param.json`, icon and Home backgrounds |
| `source/tools/package_ptdl.sh` | Packaging: the app folder, the zip and the `.ffpkg` image |
| `source/tools/ptdld/` | Torrent & DL's background service (`ptdld`) and its web panel |

**What you need:** Linux with clang 18, Python 3 with Pillow, and the toolchain the PS Play tree sets up in `.deps/`: the PS5 payload SDK, ps5-opengl and the PacBrew packages. The PS Play README and `source/docs/` describe it.

**To build:**

```
cd source
make app PS5_OPENGL_PREFIX=$PWD/.deps/ps5-opengl/current HOST_CXX=clang++
bash tools/package_ptdl.sh
```

The result is in `source/dist/`.

## Credits and licences

- **InsideMatrixDEV**: Torrent & DL and PS Play.
- **ps5-homebrew-ui** by BlackBearReloaded (GPL-3.0-or-later): the UI kit the app is built on.
- **libtransmission 3.00** (GPL-2.0 or GPL-3.0, some files MIT/BSD): the torrent engine.
- **curl** (curl licence), **Mbed TLS** (Apache-2.0), **libevent** (BSD-3-Clause), **libpsl** (MIT), **zstd** (BSD), **zlib** (zlib licence).

Torrent & DL is released under the **GPL-3.0-or-later**.

Torrent & DL is not affiliated with or endorsed by Sony Interactive Entertainment. Download only content you have the right to download.
