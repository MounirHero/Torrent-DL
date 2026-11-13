# PS Play HEN (PPH)

Based on OnionHEN by LightningMods / Lightning & Team (GPL-3.0-or-later).
All credit for the SceShellUI injection mechanism and overlay architecture goes to them.

## What it does

PPH is a resident overlay daemon that runs alongside kstuff.  It injects a module into
SceShellUI (the console's Home process) that:

- **Draws the PS Play control panel** when you tap the touchpad on the Home screen or
  hold L3+R3 for 1 second from anywhere (including during a game).
- **Shows a mini music bar** at the top of the Home when PS Play's resident service (ppd)
  is playing music in the background.
- **Monitors downloads** and shows their progress in the panel.
- **Contains the PS Play panel**, showing the current track, playback controls (L1/R1 prev/next,
  L2/R2 volume, Square stop), and download progress.

## How to use

1. Run kstuff (as usual).
2. Send `pph_daemon.elf` to elfldr (:9021).  PS Play's integration page does this for you.
3. PPH stays alive and re-injects after SceShellUI restarts.

## Firmware support

Firmware 4.00 is the primary target (allproc 0x27EDCB8).  The offset table covers
1.x–12.x using OnionHEN's values.

## Phase 2 (next)

- Real Mono hook resolution for OnRender (drawing from inside SceShellUI).
- Full NID-based GetData hook so the touchpad on the Home is intercepted reliably.
- Fan manual override from the panel (hold L1+R1).
- Quick payload launcher (payloads in /data/ps_play/pph/payloads/).
- Settings integration: PPH section in PS Play Settings.

## Sources

- `daemon/pph_daemon.c`     — main watchdog, finds SceShellUI, calls the injector
- `daemon/pph_inject.c`     — minimal ptrace-based ELF injector (from NineS/libonion_elfldr)
- `daemon/pph_proc.c`       — process lookup via sysctl kern.proc
- `daemon/offsets.cpp`      — per-firmware allproc offsets (from OnionHEN)
- `shellui/pph_shellui.cpp` — the injected module: panel drawing, state, input
- `shellui/pph_hooks.cpp`   — NID-based dlsym hook installation
- `shellui/pph_types.h`     — shared GamePadData / MonoObject types

## License

GPL-3.0-or-later.  See COPYING.  The overlay architecture is derived from OnionHEN;
the PS Play control panel, music integration, and the ppd IPC protocol are original.
