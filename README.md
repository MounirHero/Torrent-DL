# Torrent & DL

Torrent & DL is a download manager for the PS5. Direct links and torrents in one app, downloads that keep running in the background, debrid accounts, search, and a web panel so you can send stuff to the console from your phone or PC.

It's tested on a real PS5 and works. Install it, open it once, and from then on you can basically forget about it: paste a link or a magnet, close the app, go play something, and the files are there when you come back.

- **Title ID:** `PTDL00000`
- **Version:** 1.0
- **Where files go:** wherever you choose for each download. By default links go to `/data/download` and torrents to `/data/torrent`
- **Web panel:** `http://<PS5 address>:7777` (protected by a 4 digit PIN)

## The app

This is the main screen. Everything that's downloading is in the list on the left, links and torrents together. The panel on the right always shows the one you have selected: speed down and up, time left, how much is done, peers, a map of the pieces and the files inside.

![Downloading](screenshots/01-downloading.png)

A direct link, and a torrent that a debrid account (Real-Debrid here) is downloading on its servers for you:

| | |
|---|---|
| ![A direct link](screenshots/04-link-panel.png) | ![Cloud job](screenshots/12-cloud-job.png) |

Search looks in all your sources at once. If your debrid account already has a result, it's marked as "Ready", wich means it comes down straight away at full speed:

![Search](screenshots/05-search.png)

Settings is one list split in sections: downloads, folders, torrents, cloud accounts and search sources. On the right you always get a short explanation of what the selected option does.

| | |
|---|---|
| ![Settings](screenshots/19-settings.png) | ![Cloud accounts in settings](screenshots/03-settings.png) |

For a torrent you can pick only the files you want and give each one a priority. The Options menu has everything else for the selected download (pause, retry, remove, delete with the file…):

| | |
|---|---|
| ![Choose files](screenshots/15-choose-files.png) | ![Options](screenshots/07-options.png) |

Before a download starts you choose where it goes: console storage, a USB drive, extended storage, the folders you used last, or a new folder.

| | |
|---|---|
| ![Choose the folder](screenshots/08-choose-folder.png) | ![Places](screenshots/09-folder-places.png) |

And the QR code that opens the web panel on your phone, already unlocked:

![QR panel](screenshots/06-qr-panel.png)

## Debrid accounts

This is the part I like the most. Connect a debrid account and torrents go through it first: the service downloads the torrent on its own servers, even if there are no seeds anywhere near you, then the files arrive on the PS5 as normal direct links, as fast as your connection goes. Links from file hosters (the ones with waiting times and slow free downloads) get unlocked by your account too.

| Service | How you connect it | Shows "Ready" in search |
|---|---|---|
| Real-Debrid | QR on the PS5 | |
| AllDebrid | QR on the PS5 | |
| Premiumize | API key | ✓ |
| TorBox | API key | ✓ |
| Debrid-Link | API key | ✓ |
| Offcloud | API key | ✓ |
| put.io | API key | |

With **Real-Debrid** and **AllDebrid** you scan the QR on the PS5, approve on the site and thats it, nothing to type. For the others the QR opens the web panel on your phone already on that account, you paste your API key and press Connect. There's a button in the panel that takes you to the page of the service where the key is, so you don't have to look for it.

| | |
|---|---|
| ![Connect with a code](screenshots/13-connect-account.png) | ![Connect with an API key](screenshots/21-connect-key.png) |

Once it's connected you can see your plan and how many days are left, browse everything in your cloud and download any of it to the PS5, turn the account off for a while, or sign out:

| | |
|---|---|
| ![Account](screenshots/20-account.png) | ![Cloud files](screenshots/14-cloud-files.png) |

You don't lose anything if the cloud can't handle a torrent: if it refuses it, or it sits at 0% for 15 minutes, the console's own torrent engine takes over automatically.

## Everything it does

- **Any direct link.** HTTP and HTTPS, any kind of file. It goes by what the server actually sends, not by the extension in the address, and file host pages it knows are followed to the real file.
- **Fast links.** Big files come down over several connections at once (8 by default, 1 to 16 in Settings) when the server allows it. Pause it, restart the console, and it continues from where it stopped.
- **Torrents and magnets**, up to 5 at the same time. BitTorrent v2 and hybrid `.torrent` files are supported, and a link to a `.torrent` file starts the torrent directly.
- **A real torrent engine.** Choose the files you want and their priority (skip, low, normal, high), also before the torrent starts if you turn on "Choose the files first". Pieces in order when you want to watch something while it downloads, otherwise rarest first, which is faster. uTP, up to 200 peers per torrent, no upload limit, and port 51413 gets opened on your router automatically when the router allows it (UPnP / NAT-PMP). Settings shows you if it worked.
- **Your folders.** You pick the folder every time, or turn that off and use the defaults. The default folders can be changed too.
- **Background downloads.** The work is done by `ptdld`, the app's own background service. Close the app, the downloads keep going.
- **Nothing gets lost.** Restart the app, the service or the whole console (then open the app once so the service starts again) and every download carries on from where it was. Paused stuff stays paused. If the network drops, downloads wait and start again on their own when it comes back.
- **DNS of your choice.** Cloudflare (default), Google, Quad9 or your network's one. Handy if your provider's DNS blocks trackers or sites. If the one you chose doesn't answer, it uses the network's one.
- **Search** with 5 built-in sources (Torrents-CSV, The Pirate Bay, YTS, EZTV, NYAA) plus your own Prowlarr, Jackett or any Torznab indexer. Every source can be turned on and off.
- **Web panel** for phone and PC, see below.
- **Updates itself.** Install a new version and it replaces the old service by itself. Running downloads just continue in the new one.

## What you need

- A jailbroken PS5 with an **ELF loader on port 9021**. The app uses it to start its background service, and to replace it after an update.
- Something to install `.ffpkg` images, for example **ShadowMountPlus**, which mounts whatever it finds in `/data/homebrew`.

## Install

1. Download `PTDL00000.ffpkg` from [Releases](../../releases).
2. Copy it to **`/data/homebrew/`** on the PS5 (FTP is the easiest way).
3. ShadowMountPlus mounts it and **Torrent & DL** appears on the Home screen.

The `PTDL00000` folder in this repo is the same app as a normal folder, except `sce_module/libc.prx` wich can't be shared here. It's inside the release image, and `PTDL00000/sce_module/README.txt` tells you where to get it.

## First start

1. Open **Torrent & DL**. The first time, it starts its background service through the ELF loader. It takes a few seconds.
2. The main screen shows a **QR code**, the address of the panel and a **4 digit PIN**.
3. Scan the QR with your phone. The panel opens already unlocked, because the link carries the PIN and your browser remembers it.

On a PC open `http://<PS5 address>:7777` and type the PIN.

That's all the setup there is. The buttons you can use are always shown at the bottom of every screen, so there's nothing to learn.

## Web panel

Open `http://<PS5 address>:7777` on any phone, tablet or PC on the same network as the PS5. It's made for both: on a phone you get big cards and a bar at the bottom (Downloads, Search, Cloud, Settings), on a PC tabs at the top and more things side by side.

| | | |
|---|---|---|
| <img src="screenshots/10-web-panel.png" alt="Downloads on a phone" width="240"> | <img src="screenshots/22-web-search.png" alt="Search on a phone" width="240"> | <img src="screenshots/16-web-accounts.png" alt="Debrid accounts on a phone" width="240"> |
| <img src="screenshots/11-panel-files.png" alt="Choosing a torrent's files" width="240"> | <img src="screenshots/17-web-key.png" alt="Pasting an API key" width="240"> | |

On a PC:

![Web panel on a PC](screenshots/18-web-desktop.png)

![Debrid services on a PC](screenshots/23-web-services.png)

![Settings on a PC](screenshots/24-web-settings.png)

From the panel you can:

- **Download**: paste a link or a magnet. It also understands an address without `https://` and a bare info hash.
- **Send files**: tap the box or drop files on it. A `.torrent` starts as a torrent, anything else (any type, any size) is copied to the PS5.
- **Choose the folder**: with "Ask where to save" on, the panel asks where each thing goes, same as on the PS5.
- **Search** and send any result to the PS5 with one tap.
- **Follow the queue** live: pause, resume, remove, clear the finished ones, choose a torrent's files.
- **Manage your debrid accounts** and browse your cloud.
- **Change the settings**, including your Prowlarr, Jackett and your own search sources (those are set only from the panel).

## Search sources

Search works out of the box with **Torrents-CSV**, **The Pirate Bay**, **YTS**, **EZTV** and **NYAA**. Turn each one on or off in Settings, on the PS5 or in the panel.

To add your own indexers:

1. Open the web panel and go to **Settings**.
2. Fill in the address and API key of your Prowlarr (like `http://192.168.1.10:9696`) or Jackett (like `http://192.168.1.10:9117`) and press **Save**. Any other Torznab source goes under **Add a source**: a name, its address (or a full URL with `{q}` for the search text and `{key}` for the key) and the API key if it needs one.
3. Search from the PS5 or from the panel. Results from every source that's on are shown together, sorted by seeds.

API keys are stored only on the PS5 (`/data/ptdl/ptdld/settings.txt`). The panel never shows them back, only whether one is saved.

## Folders

| Path | What's in it |
|---|---|
| `/data/download` | Direct downloads, unless you choose another folder |
| `/data/torrent` | Torrents and magnets, unless you choose another folder |
| Any folder you choose | Under `/data`, on a USB drive (`/mnt/usb0`…) or on extended storage (`/mnt/ext0`…) |
| `/data/ptdl/ptdld` | The service: `settings.txt`, `pin.txt`, `ptdld.log`, `accounts.txt` (debrid keys, readable only by the service), `cloud_jobs.txt`, `incoming/`, `bt/` (torrent state) |
| `/data/ptdl` | The app's own data |

## Ports

| Port | Used for |
|---|---|
| 7777 | Web panel (local network) |
| 7778 | The app talking to the service (only inside the console) |
| 9021 | ELF loader, to start the service and replace it after an update |
| 51413 | Torrents (opened on the router automatically when possible) |

## Troubleshooting

- **"The download service is not running"**: the ELF loader on port 9021 isn't running. Start it and open the app again.
- **The panel doesn't open**: your phone or PC must be on the same network as the PS5, check the address under the QR. If the PS5 switched network (from Wi-Fi to a hotspot for example) the panel moves to the new address by itself after a few seconds. Still nothing? Options > Restart the download service.
- **"Wrong PIN"**: press the touchpad on the PS5 to see the current PIN. △ makes a new one (every device will have to type it again).
- **Search finds nothing**: check that at least one source is on.
- **"Service update waits for the torrents to finish"**: you installed a new version while the old service still had a torrent running. It keeps the old one until the torrents are done or removed, then swaps it by itself.
- **"Old download service in use: no ELF loader on port 9021"**: same thing, but the loader isn't running so the new service can't start. Start the loader and reopen the app.
- **"Torrent not started"** after sending a `.torrent`: the reason is written on the same row, usually the file is damaged.
- **A debrid account says the key is wrong**: copy it again from the service's site, sometimes a space ends up at the end.
- **Logs**: `/data/ptdl/ptdld/ptdld.log`. If you open an issue please attach it, it helps alot.

## Not there yet

- Scheduled downloads.
- `ftp://` links (only HTTP and HTTPS for now).
- Prowlarr, Jackett and custom sources can be set only from the web panel, not from the PS5.

## Source code and building

The full source is in [`source/`](source), under the **GPL-3.0-or-later** ([`LICENSE`](LICENSE)).

| Path | What it is |
|---|---|
| `source/src/concepts/torrentdl.cpp` | The app |
| `source/tools/ptdld/` | The background service (`ptdld`), the debrid accounts and the web panel |
| `source/apps/ptdl/sce_sys/` | `param.json`, icon and backgrounds |
| `source/tools/package_ptdl.sh` | Packaging: app folder, zip and `.ffpkg` |

**You need:** Linux with clang 18, Python 3 with Pillow, and the toolchain set up in `.deps/` (PS5 payload SDK, ps5-opengl and the PacBrew packages). `source/docs/` explains how to get it.

**Build:**

```
cd source
make app PS5_OPENGL_PREFIX=$PWD/.deps/ps5-opengl/current HOST_CXX=clang++
bash tools/package_ptdl.sh
```

The result ends up in `source/dist/`.

## Credits

- **InsideMatrixDEV**: Torrent & DL.
- **ps5-homebrew-ui** by BlackBearReloaded (GPL-3.0-or-later): the UI kit the app is built on.
- **libtransmission 3.00** (GPL-2.0 or GPL-3.0, some files MIT/BSD): the torrent engine.
- **curl** (curl licence), **Mbed TLS** (Apache-2.0), **libevent** (BSD-3-Clause), **libpsl** (MIT), **zstd** (BSD), **zlib** (zlib licence), **cJSON** (MIT).

Torrent & DL is released under the **GPL-3.0-or-later**.

Not affiliated with or endorsed by Sony Interactive Entertainment. Only download things you have the right to download.
