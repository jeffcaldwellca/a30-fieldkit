# A30 Field Kit - Design

Date: 2026-12-03
Status: implemented in v0.1.0. This is the original design; the README and the
guides in `docs/` are the up-to-date reference, and notes below mark where the
build differs.

## Intent and why

Turn a Miyoo A30 handheld into a pocket field device for **authorized** security
work. It gives a real Linux shell, both on the device itself and over SSH from a
laptop or phone, plus a menu of one-button network checks against the network
the tester is cleared to test, with every action logged for the report.

The A30 is cheap, pocketable, has a decent screen and physical buttons, and runs
Linux. It is not a radio tool: it has 2.4 GHz Wi-Fi only, no Bluetooth/NFC/RFID/
IR/sub-GHz, and no confirmed USB host support. So it is positioned as a **terminal
and network checker**, not a Flipper Zero or Wi-Fi Pineapple replacement.

## Goals

1. **On-device terminal** good enough for real use: a correct terminal (colours,
   cursor movement, full-screen programs such as `vi`, `less`, `top`) with an
   on-screen keyboard designed around the A30's D-pad, face and shoulder buttons.
2. **SSH access** to the same device shell from a laptop or phone.
3. **Presets mode**: a menu of one-button network checks with a scrollable
   results viewer.
4. **Evidence log**: every preset run and every shell session (on-device and
   SSH) saved to the SD card with timestamp and network context.
5. **Desktop development build**: the same app runs in a window on macOS or
   Linux so most work and testing happens without the device.
6. Lives alongside spruceOS as a normal app; games and the rest of the device
   keep working.

## Non-goals

- Over-the-air Wi-Fi attacks: monitor mode capture, packet injection, rogue or
  fake access points, deauthentication. (The hardware cannot do these properly.)
- Flipper-style radio features (sub-GHz, NFC, RFID, IR, BadUSB).
- Heavy frameworks (Metasploit and similar); 512 MB RAM rules them out.
- 5 GHz anything.
- Replacing spruceOS or building a custom OS image.

## Anti-goals (failure even if it "works")

- **Accidentally scanning something out of scope.** Presets only target the
  currently connected subnet or a target list the tester wrote on the SD card in
  advance; every run shows the exact command and target and asks for
  confirmation; oversized ranges are refused (see Scope guard).
- **A terminal that is painful to type in.** If common commands take an
  unreasonable number of presses, the keyboard design has failed.
- **Breaking the device for normal use**: leaving SSH open with a default
  password, leaving background processes running after exit, or modifying
  spruceOS files.
- **Unlogged actions**: a preset that ran but left no record.

## Constraints

- **SoC**: Allwinner A33, quad-core Cortex-A7 (32-bit ARMv7, hard-float),
  512 MB RAM. Binaries are cross-compiled for `arm-linux-musleabihf` and
  statically linked so they don't depend on the device's libraries.
- **Display**: 2.8" 640×480 IPS. *To verify on hardware:* the panel is believed
  to be mounted rotated (framebuffer may be 480×640 portrait). The display layer
  must support a rotation setting.
- **Input**: buttons arrive as Linux input events (`/dev/input/event*`). Exact
  key codes must be captured on the device (a small probe tool is part of the
  build).
- **Firmware**: spruceOS on the SD card. *To verify:* app folder format
  (`/mnt/SDCARD/App/<name>/` with `config.json` + launch script), whether
  spruceOS already ships an SSH server, Wi-Fi interface name (`wlan0`
  assumed), and that apps run as root (needed for some scan types).
- **Network**: 2.4 GHz Wi-Fi client only.

### Verified from spruceOS source (2026-12-03)

spruceOS `spruce/scripts/platform/tina-stock/A30.cfg`: `DISPLAY_ROTATION="270"`,
640×480; buttons on `/dev/input/event3` with codes UP 103, DOWN 108, LEFT 105,
RIGHT 106, A 57, B 29, X 42, Y 56, L1 15, L2 18, R1 14, R2 20, START 28,
SELECT 97, MENU 1. Apps are `App/<name>/config.json` (`label`, `icon`,
`launch`, `description`, `devices`) plus a launch script. spruceOS runs its own
Dropbear on port 22, so Field Kit's SSH uses **port 1337**. The A30 has an RTC
(`/sys/class/rtc/rtc0`); spruceOS stops `ntpd` at boot.

## Approaches considered

**A. Assemble existing pieces.** Port an existing handheld terminal app with an
on-screen keyboard, put shell-script presets behind a simple list menu, use
spruceOS's SSH. Fastest to first result, but three loosely joined tools with an
inherited keyboard layout that is hard to change.

**B. One custom app on a proven terminal engine - chosen.** A single native app
written for the A30 screen and buttons with a Terminal mode and a Presets mode,
using an established terminal-emulation library rather than a home-grown one,
plus a desktop build for development. More up-front work, but one coherent tool
with controls designed for this device.

**B** was chosen.

## Design

### Architecture

Single C11 program, `fieldkit`, in three layers:

1. **Platform layer** (swappable at build time)
   - *Device*: draws to the Linux framebuffer (`/dev/fb0`) with rotation
     support; reads buttons from evdev. No SDL dependency on the device.
   - *Desktop*: SDL2 window at 640×480 (optionally 2× scaled); keyboard keys
     mapped to A30 buttons, plus direct typing passthrough for convenience.
2. **Core**
   - Terminal: `libvterm` (MIT, used by Neovim) handles emulation; the app owns
     the pty (`forkpty`), rendering, and scrollback.
   - On-screen keyboard state machine.
   - Preset engine: config parsing, scope computation, command execution in a
     pty, output capture, logging.
3. **UI**: software-rendered into a 640×480 buffer with a bitmap font (e.g.
   Terminus or Spleen; 8×16 gives 80 columns × 30 rows with the keyboard hidden).

### Modes

- **Terminal mode**: full-screen shell. The on-screen keyboard is an overlay
  that can be shown or hidden. With it hidden, the D-pad sends arrow keys and
  shoulders scroll back through output.
- **Presets mode**: list of presets → confirmation screen (exact command, target,
  network) → live output viewer → saved log. B cancels a running preset.
- A button (Menu) switches modes; holding it exits the app cleanly, killing any
  child processes it started.

### On-screen keyboard (proposed mapping, configurable)

| Button | Keyboard shown | Keyboard hidden |
|---|---|---|
| D-pad | move key cursor | arrow keys |
| A | type selected key | - |
| B | backspace | - |
| X | space | - |
| Y | Tab | Tab |
| Start | Enter | Enter |
| L1 / R1 | previous / next layer (lower, upper, symbols) | scroll back / forward |
| L2 | toggle Ctrl modifier (next key is sent with Ctrl) | Ctrl modifier |
| R2 | Esc | Esc |
| Select | show / hide keyboard | show / hide keyboard |
| Menu | switch mode (hold to exit) | same |

The keyboard includes a row of user-defined quick strings (e.g. `ls -la`,
`cd /mnt/SDCARD`, `| less`), read from config, to cut down on presses.

### Presets

Defined in a config file on the SD card so they can be edited without
rebuilding. Each preset has: name, description, command template, and target
type (`none`, `current-subnet`, `target-list`, or `single-target` picked from a
list). Starter set:

| Preset | Target | Tool |
|---|---|---|
| Network info (IP, gateway, DNS, SSID, signal) | none | busybox `ip`, `wpa_cli` |
| Nearby Wi-Fi networks (SSID, channel, signal) | none | `wpa_cli scan` / `iw` |
| Find hosts on this network | current subnet | `nmap -sn` |
| Common open ports | target list | `nmap --top-ports 100` |
| Service versions | target list | `nmap -sV` |
| Reachability / route | single target | `ping`, `traceroute` |
| DNS lookup | single target | `drill` or busybox `nslookup` |
| HTTP headers | single target | `curl -I` |

Target lists are plain text files in `FieldKit/targets/`, one IP, CIDR range
or hostname per line, `#` comments.

**Where `single-target` targets come from**: the picker
shows (1) entries from the target-list files, (2) the current gateway, and
(3) hosts found by the most recent "Find hosts on this network" run on the
*current* subnet (the app keeps that result per subnet). There is no free
typing of targets in Presets mode; ad-hoc work belongs in the terminal.

### Scope guard

- `current-subnet` is computed from the Wi-Fi interface address and netmask.
- Ranges larger than /22 are refused unless they come from a target-list file.
- Every run shows the resolved command and targets on a confirmation screen
  before anything is sent.

### Logging

Each preset run writes `FieldKit/logs/YYYYMMDD-HHMMSS-<preset>.log` with a
header (timestamp, interface IP/mask, gateway, SSID, exact command, targets)
followed by full output and exit status.

**Shell session logging (on by default).** Every shell
session, on the device and over SSH, is saved as a plain-text transcript in
`FieldKit/logs/sessions/YYYYMMDD-HHMMSS-<device|ssh>.log`, with the same header
(time and time source, IP, SSID) plus the SSH client address for SSH sessions.
Transcripts are rendered text, not raw escape codes: lines are written as
libvterm scrolls them off the screen, and the final screen is written at
session end. Full-screen programs (`vi`, `top`) are logged as their final
screen only. A single setting in `fieldkit.conf` turns logging off.

- *On-device*: the app already owns the pty and the libvterm screen, so it
  writes the transcript directly.
- *SSH*: dropbear runs a forced command, `fieldkit --log-shell`, a headless
  mode of the same binary that opens a pty for the real shell, relays bytes
  to the SSH client untouched, and feeds a libvterm instance used only to
  produce the transcript. Same rendering code, no separate recorder.

### Device clock

The A30 likely has no clock that keeps time while powered off, and client
networks may have no internet. The app tries NTP when the app starts and when
Wi-Fi connects, and offers a "Set time" item in Presets mode for manual entry.
Every log header records the time source: `ntp` (with server), `manual`, or
`unsynced`. Unsynced runs are allowed but the confirmation screen and log
header show a clear warning.

### SSH

- `dropbear` (static build) unless spruceOS already provides a suitable server.
- Key-only authentication: public keys from `FieldKit/ssh/authorized_keys`;
  password login disabled.
- Off by default; toggled from Presets mode; stopped when the app exits unless
  set to stay on ("SSH after exit" in Presets, saved to `fieldkit.conf`).
- Left running, it must not stay open forever: a detached `fieldkit --ssh-watch`
  stops it after `[ssh] stop_after_idle` minutes with nobody connected (boot-time
  clock, so time asleep counts), and `sshd_stop` ends the watcher.
- Presets run from a shell (`fieldkit --run`) drive the same Presets code
  without a screen, so scope checks, the targets offered and logs can't drift
  from the on-screen version.
- Login shell is the same shell the on-device terminal uses. Stretch goal:
  on-device terminal runs inside `tmux` so an SSH session can attach to the same
  session.

### Bundled tools

Statically built for armv7 musl and shipped in `FieldKit/bin/`: busybox (full
applet set), dropbear, nmap (with its data files), curl, drill, tmux, and `iw`
if the kernel's Wi-Fi driver supports it. The app puts `FieldKit/bin` first in
`PATH` for its shell.

### SD card layout

```
/mnt/SDCARD/App/FieldKit/
  config.json, launch.sh, icon.png   # spruceOS app entry (format to verify)
  fieldkit                           # main binary
  bin/                               # bundled tools
  share/nmap/                        # nmap data files
  fieldkit.conf                      # settings, keyboard map, quick strings
  presets.conf
  targets/  logs/  ssh/
```

### Build and repo

- `make desktop` builds the SDL2 desktop version (macOS or Linux).
- `make dist` builds a static ARMv7 binary in an Alpine container under
  emulation and assembles the SD-card folder under `dist/`.
- Third-party tool builds are scripted so they can be reproduced.

### Testing

- Unit tests (run on the desktop, in CI) for the keyboard state machine, config/preset parsing,
  subnet/scope computation, and log header formatting.
- Desktop build exercised by hand for terminal correctness (`vi`, `less`, `top`).
- On-device checklist: display orientation, button codes, pty shell, each
  preset, SSH key login, clean exit back to spruceOS.

## Distribution

Releases are built by CI from a version tag: the SD-card zip, the corresponding
source for every bundled GPL, LGPL or NPSL package, and a licence list
(`THIRD_PARTY.txt`) in each build. `dist/` and built third-party binaries are not
committed to the repository.

## Left to the builder

Font choice, colours and visual style; exact config file syntax; which optional
tools build cleanly (drop any that don't); the probe tool's exact form; the order
of work, as long as the desktop build comes first.
