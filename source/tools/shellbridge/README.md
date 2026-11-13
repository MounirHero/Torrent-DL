# PS Play shell bridge (Part B foundations)

Two payloads that let PS Play run code inside the system shell (SceShellUI), built OUTSIDE PS Play so the risky work never
touches PS Play's own process. PS Play uses only the safe elf-loader path it already uses for every payload.

- **psplay-shell.elf** - the injector. PS Play sends it to the elf loader (port 9021). It finds SceShellUI and injects
  psplay-shellui.sprx with libNineS (ptrace + a small stager, OnionHEN's engine). The sprx is read from
  `/data/ps_play/shell/psplay-shellui.sprx`; the result is written to `/data/ps_play/shell/inject_result.txt`.
- **psplay-shellui.sprx** - the shell-side library. module_start shows a notification ("PS Play is now in the system
  shell") and opens a command socket on 127.0.0.1:9099 ("ping" -> "pong", "version"). No hooks into the shell yet: those
  are added one at a time, with testing, in a later step.

## Build
Needs the PS5 payload SDK: `PS5_PAYLOAD_SDK=/path make`. Put the two outputs in PS Play's `assets/payloads/` (the injector)
and let PS Play copy the sprx to `/data/ps_play/shell/` before sending the injector.

## Credit
libNineS and libonion_proc are from OnionHEN (LightningMods et al.), GPL-3.0-or-later.
