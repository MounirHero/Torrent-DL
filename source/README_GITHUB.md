<p align="center">
  <img src="images/banner.png" alt="PS Play" width="820">
</p>

<p align="center">
  <b>A complete media center for the jailbroken PS5.</b><br>
  Video, music, photos, IPTV, Stremio, DLNA, files, downloads, torrents, emulators and a web panel, in one native app.
</p>

<p align="center">
  <img alt="Platform" src="https://img.shields.io/badge/platform-PS5%20(jailbroken)-0070d1">
  <img alt="Version" src="https://img.shields.io/badge/version-beta1-4b8fe8">
  <img alt="License" src="https://img.shields.io/badge/license-GPL--3.0--or--later-2ea44f">
  <a href="https://ko-fi.com/insidematrixdev"><img alt="Ko-fi" src="https://img.shields.io/badge/support-Ko--fi-ff5e5b"></a>
</p>

---

## What is PS Play

PS Play is a native homebrew app for the PS5, drawn with OpenGL, that brings together everything you want from a
media center: your films and series, your music, your photos, live TV, streaming addons, your files on the console,
on USB and on your PC, downloads and torrents, and retro games. A web panel lets you control it all from your phone
or PC.

## Highlights

| | |
|---|---|
| **Video** | FFmpeg player with subtitles, OpenSubtitles, automatic subtitles (Whisper), resume, next episode, picture-in-picture above everything |
| **Streaming** | Stremio addons with catalogs, series and sources; IPTV (M3U, Xtream) with TV guides and recording; DLNA renderer and browser |
| **Music** | Library from USB and the console, synced lyrics, karaoke, EQ, embedded covers, song recognition |
| **Gallery** | Albums, your PS5 screenshots and screen recordings, photo screensaver |
| **Files** | Two-pane file manager, SMB / FTP / SFTP / NFS, copy to and from your PC, PKG install, ZIP |
| **Downloads** | Background queue, mirrors, link resolver, torrents and magnet links |
| **Games** | Your PS5/PS4 games, saves and cheats; save editor (decrypted saves, hex editor, re-signed for you); PS1 / PS2 / PSP discs (ISO, BIN, CHD) to installable PS4 packages (.pkg); LZ4 game compression (AMPR); emulators for NES, Game Boy, Mega Drive, Master System, Game Gear, Atari 7800, PS1 and PS2 (PS5SX2); Homebrew Store; Payload Hub |
| **Web panel** | From your phone or PC: remote, files, downloads, IPTV guide, library, settings, Shop and Streaming management; PIN and HTTPS |
| **For everyone** | 5 languages, screen reader, high contrast, voice commands, 13 animated backgrounds, a home you arrange your way |

The full list is in [FEATURES.md](FEATURES.md).

## Screenshots

<!-- Add your captures to images/ and list them here, for example:
<p align="center">
  <img src="images/home.png" width="49%"> <img src="images/player.png" width="49%">
  <img src="images/stremio.png" width="49%"> <img src="images/webpanel.png" width="49%">
</p>
On the PS5: press the Create button, then copy the pictures from the Gallery (Screenshots album) with the web panel. -->

*Screenshots coming soon.*

## Install

1. Download the latest release and extract it: you get the folder `PSPL47000`.
2. Copy it to `/data/homebrew/` on your jailbroken PS5 (etaHEN).
3. Start PS Play from your homebrew launcher.

**Coming from the ELF version (PSPlay 2.5 "ULTIMATE")?** Clean `/data/ps_play` first: see
[INSTALL.md](INSTALL.md#coming-from-the-elf-version-psplay-25-ultimate-ps5mediaplayerproelf).

## Documentation

- [INSTALL.md](INSTALL.md) - requirements, install, update, moving from the ELF
- [FEATURES.md](FEATURES.md) - everything PS Play does
- [KNOWN_ISSUES.md](KNOWN_ISSUES.md) - known problems and limits of beta1
- [ROADMAP.md](ROADMAP.md) - what is in development

## Web panel

Open `http://<PS5 address>:2124` on your phone or PC (the address is on the last page of the setup guide and in
Settings). Set a PIN in Settings > Network > Sharing & remote; turn on the secure panel there to use
`https://<PS5 address>:2125` and install it as an app on your phone.

## Credits

**Created and developed by** InsideMatrixDev / MounirHero

**Special thanks** to **stuey-81** and **sword.pdf**.

PS Play is built on the work of many people: BlackBearReloaded (ps5-homebrew-ui, ps5-opengl), Mesa, the PS5 Payload
SDK (John Törnblom, ps5-payload-dev), etaHEN (LightningMods), PacBrew, Genesis Plus GX, ClownMDEmu, SMS Plus,
Gambatte, fixGB, FCEUmm, PCSX-ReARMed, ProSystem, libretro, PS5SX2 (sword.pdf), rcheevos, LibOrbisPkg (Maxton), libchdr,
PS-Classics-fPKG-Builder (SvenGDK), LZ4 Game Compressor (gameboy829), ampr_emu (drakmor), ps5-sd-tool (c0w-ar), FFmpeg, Mbed TLS, libsmb2,
libnfs, libssh2, libdht, moonlight-common-c, LibVNCServer, cJSON, zlib, stb, NanoJPEG, whisper.cpp / ggml, eSpeak NG,
Chromaprint, Lua, Ladybird LibJS, Homebrew Hub, NexGen99, Stremio, SponsorBlock, and the fonts Inter, Montserrat,
DejaVu, Bebas Neue, Press Start 2P and Patrick Hand. The complete list is in the app: Settings > System > App info.

Thanks to the PS5 homebrew community and to everyone who tests and uses PS Play.

## Support

If you like PS Play, you can support its development on **[Ko-fi](https://ko-fi.com/insidematrixdev)**.

## License

PS Play is released under the **GPL-3.0-or-later**. Every project it uses keeps its own license.

PS Play is not affiliated with or endorsed by Sony Interactive Entertainment. "PlayStation" and "PS5" are trademarks
of Sony Interactive Entertainment Inc.
