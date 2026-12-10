# Remote access over Tor, and screen off - Design

Date: 2026-12-09
Status: proposed

Two independent features, built in this order:

1. **Screen off** (small change): blank the A30's screen while Field Kit keeps running.
2. **Remote access over Tor** (project): reach Field Kit's SSH from anywhere through a
   Tor onion service, with no account and no company's server in the path.

## Intent and why

The A30 is used as a pocket SSH box: it sits in a bag, on whatever network it's
connected to (a client site, a hotel, a phone hotspot), and the tester works on it
from a laptop or phone. Today that only works when both are on the same network,
and the lit screen drains the battery for nothing.

- **Remote access**: SSH into the A30 from anywhere, behind any NAT, without an
  account with any service and without running a server of your own. The screen
  shows everything needed to connect. It keeps running in the background after
  leaving the app, like SSH already can.
- **Screen off**: turn the screen dark while the A30 works in a bag; any button
  brings it back.

## Goals

- One Presets item turns remote access on; the screen then shows the onion
  address, port, a QR code and a ready-to-type `ssh` line.
- The onion address stays the same across reboots, so it can be saved once in the
  laptop's `~/.ssh/config`.
- Optionally, remote access starts by itself whenever Field Kit opens.
- It keeps running after leaving Field Kit when SSH does, and stops when SSH stops
  (including SSH's idle auto-off).
- Screen off from Presets, plus an optional idle timer; any button wakes it, and
  that press does nothing else.

## Non-goals

- Starting at boot. spruceOS has no supported way for an app to do this
  (see `docs/SSH.md`), and modifying spruceOS is an existing anti-goal.
- Routing the A30's own traffic through Tor, or any general VPN (no TUN device, no
  exit traffic). Tor here only carries inbound SSH.
- Exposing anything over Tor other than Field Kit's SSH port.
- Turning the screen on or off over SSH (needs the running app and the CLI to talk
  to each other; not worth it for this).
- UPnP, public relays (bore.pub, localhost.run), EasyTier, ZeroTier: considered and
  rejected (see Approaches).

## Anti-goals (failure even if it "works")

- **Leaving the A30 reachable when the user thinks it's off.** Tor must stop
  whenever SSH stops, by every path: the Presets item, `fieldkit --ssh-stop`, app
  exit with "SSH after exit: stops", and the idle watcher.
- **Failing silently.** If Tor can't connect (clock wrong, no network, Tor blocked),
  the connect screen says so in plain words instead of sitting at a spinner.
- **Landing back in spruceOS with a black screen.** The backlight is restored on
  every exit path Field Kit controls.
- **A bump in the bag doing something.** The waking press is swallowed.
- **Weakening SSH.** Tor adds a path to the same key-only dropbear; it never
  enables passwords or a second server.

## Constraints

- Device: Miyoo A30, kernel 3.4.39, ARMv7 musl, 512 MB RAM, spruceOS.
- Backlight: `/sys/devices/virtual/disp/disp/attr/lcdbl` (verified on device,
  reads `255`; `/sys/class/backlight` doesn't exist). Writing `0` is expected to
  turn it off: confirm on the device before relying on it.
- SD card (FAT) reports every file as world-writable. Tor, like dropbear, refuses
  a `DataDirectory` or `HiddenServiceDir` that isn't private (0700, owned by us),
  so both live under the existing private runtime folder
  (`sshd_pick_stage_root()`, e.g. `/run/fieldkit`).
- Tor refuses to work with a badly wrong clock. spruceOS stops `ntpd` at boot;
  Field Kit's `timesrc` already tracks `TS_UNSYNCED` / `TS_NTP` / `TS_MANUAL`.
- Bundled tools come from Alpine via `device/bundle-tool.sh` with their shared
  libraries; every bundled package must appear in `THIRD_PARTY.txt` with its source
  in releases. Alpine's tor package is BSD-3-Clause AND GPL-3.0-only, so its
  source ships with releases like the other GPL packages.
- Dropbear listens on all addresses on `[ssh] port` (1337), so the onion service
  can forward to `127.0.0.1:1337` with no change to dropbear. *Found on the device
  (2026-12-09):* spruceOS leaves the loopback interface `lo` down with no
  address, so Field Kit brings it up (127.0.0.1/8) before starting Tor.

## Approaches

### Remote access: which mechanism

Two devices behind different NATs need some third party to introduce them, so a
truly serverless option that works everywhere doesn't exist. Considered:

- **Tailscale.** Needs an account (or your own Headscale server). Rejected: the
  user wants no account.
- **ZeroTier with the A30 as its own controller.** No account, but since 1.16 the
  controller is excluded from default builds and is under a commercial
  source-available licence; bundling it in an MIT project that ships binaries is a
  problem. Rejected.
- **EasyTier.** No account, fast, works without TUN; but its public rendezvous
  server is run by the EasyTier project. Rejected by the user in favour of no
  company in the path.
- **UPnP port mapping.** Truly serverless, but only works on home routers that
  allow it, exposes SSH to the whole internet, and would modify a client's router
  during an engagement. Rejected.
- **Public relays** (bore.pub, localhost.run). No signup, but SSH becomes publicly
  reachable through a stranger's relay. Rejected.
- **Tor onion service - chosen by the user.** No account, no single operator,
  works behind almost any network, needs no TUN, packaged by Alpine. Trade-offs
  accepted: SSH is laggier than a direct connection (single-onion mode, below,
  cuts the A30's side of it), the laptop needs Tor running, and Tor traffic may be
  blocked or noticed on some networks.

### Remote access: how it's built

- **A new module in the app, modelled on `src/sshd.c` - chosen.** Same staging,
  pid-file and `/proc` checks as SSH; feeds the Presets screen, the status bar and
  `fieldkit --status`; unit-testable on the desktop like the rest of the project.
- **A shell script wrapping `tor`.** Rejected: splits start/stop/idle logic across
  two places and can't be tested the way the rest of the code is.

### Screen off: how the backlight is switched

- **Write `lcdbl` from the platform layer - chosen.** The control spruceOS itself
  uses on the A30; verified present on the device.
- **`FBIOBLANK` ioctl on `/dev/fb0`.** Rejected: not confirmed to work on this
  display driver.

## Design: screen off

### Behaviour

- **Turning it off**: a **Screen off** item in Presets (system section, near the
  SSH items). Optional `[display] screen_off_after = N` minutes without a button
  press turns it off by itself; `0` (default) = never. Only button presses on the
  device count as activity; SSH sessions and running presets don't keep the
  screen on.
- **While off**: backlight at 0; Field Kit stops rendering and presenting frames
  (it keeps pumping the terminal, presets, SSH/Tor state and the clock). Nothing
  else changes: Wi-Fi, SSH, Tor, the on-device shell and any running preset carry
  on. This isn't sleep; the power button still suspends the device as before.
- **Waking**: the first press of any button turns the screen back on, redraws, and
  is consumed: its press, hold and release do nothing else (so holding Menu while
  the screen is off wakes it but doesn't start the exit timer; a new press is
  needed). Key repeat doesn't carry over.
- **Brightness**: when turning off, read the current `lcdbl` value and write it
  back on wake, so the user's spruceOS brightness is kept. If the saved value is
  `0` or unreadable, restore a sensible default (e.g. 255 or spruceOS's level;
  builder's call).
- **Never left dark**: the backlight is restored on normal exit (hold Menu),
  SIGTERM/SIGINT/SIGHUP (already routed to the normal exit path by
  `install_quit_handlers()`), and fatal errors that reach `plat_shutdown()`.
  SIGKILL can't be handled; spruceOS's own sleep/wake restores brightness in that
  case.
- **If `lcdbl = 0` doesn't turn the backlight fully off** (only dims, or is clamped
  or undone by spruceOS): *designer's call (builder check):* try `FBIOBLANK` on
  `/dev/fb0` next; if neither works, use the lowest value that sticks plus a black
  frame, and say so in the docs. Screen off isn't dropped.
- **Out-of-band changes**: if something else turns the backlight back on while
  Field Kit thinks it's off (e.g. spruceOS after a sleep/wake), the next button
  press is handled normally rather than swallowed. Detection approach is the
  builder's call (e.g. re-read `lcdbl` on input).

### Shape in code

- `platform.h`: `void plat_backlight(int on);` (or similar). `platform_fb.c` writes
  `lcdbl`; `platform_sdl.c` simulates by presenting a black frame and ignoring
  draws until woken, so the wake behaviour can be tested on the desktop.
- The screen-off state and its "swallow the waking press" rule live in the app
  (`main.c` or a small helper), testable without hardware.
- `fk_config`: `screen_off_after` (minutes).
- `main.c` loop: the idle-off timer joins the existing timer list that sets the
  poll timeout.

## Design: remote access over Tor

### User-facing behaviour

- **Presets item**: **Remote (Tor): off** / **Remote (Tor): connecting 45%** /
  **Remote (Tor): on**. Selecting it while off starts SSH (if it isn't running) and
  Tor, and opens the connect screen. Selecting it while on opens the connect
  screen, which has a button to stop remote access. Exact button is the builder's call; the help line on screen names it.
- **Connect screen**:
  - while connecting: Tor's bootstrap percentage and the current step;
  - when ready: the onion address (56 characters, wrapped legibly), port 1337, a QR
    code of the address, and the line to type, e.g.
    `ssh -o ProxyCommand='nc -X 5 -x 127.0.0.1:9050 %h %p' -p 1337 root@<addr>.onion`,
    plus a pointer to the `~/.ssh/config` snippet in the docs;
  - on trouble: a plain message, e.g. "Clock not set: Tor needs the right time. Use
    Set time or sync NTP first", "No network", "Still trying after N min: Tor may be
    blocked on this network".
  - *Designer's call (builder check):* Field Kit never reports Tor as "failed" while
    `tor` is still running, because Tor keeps retrying and may connect later. The
    state stays "connecting", with the reason and elapsed time, so the screen never
    says it's closed while it could become reachable. Only stopping it closes it.
- **Status bar**: a short `TOR` indicator next to the SSH one (e.g. dim while
  connecting, accent when ready).
- **`fieldkit --status`**: adds Tor state and, when ready, the onion address and the
  ssh line.
- **CLI**: `fieldkit --tor-start` / `fieldkit --tor-stop`, matching
  `--ssh-start` / `--ssh-stop`.
- **Start with the app**: `[tor] start_with_app = no` (shipped default; the user
  turns it on for "self-starting"). When `yes`, opening Field Kit starts SSH and Tor
  without a press; failures show on the connect screen / status bar, not as a
  blocking dialog. *Call made by the designer:* default `no` for the public
  release, since it opens a remote path on first launch.
- **Lifetime**: Tor follows SSH.
  - `sshd_stop()` stops Tor too, so every SSH-stop path (Presets, `--ssh-stop`, app
    exit with "SSH after exit: stops", the idle watcher) also closes the remote
    path.
  - With "SSH after exit: stays on", Tor keeps running after leaving the app.
  - **Stopping remote access (decided by the user):** stops Tor, and also stops SSH
    if remote access (the Presets item, `--tor-start` or `start_with_app`) is what
    started SSH. If SSH was already running when remote access started, it's left
    running. A marker in the runtime folder records whether remote access started
    SSH; if the user stops and restarts SSH by hand in between, SSH counts as theirs
    and is left alone.

### Clock

- Before starting Tor, check `timesrc_kind()`. If `TS_UNSYNCED`, try NTP first
  (Field Kit already does `timesrc_ntp_start`); if that fails, still start Tor but
  show the clock warning on the connect screen, since the RTC may well be right.
- If Tor's own log reports clock skew, show the clock message regardless of
  `timesrc`.

### Files and staging

- On the SD card, `App/FieldKit/tor/`:
  - `onion/`: the persistent onion service keys and hostname
    (`hs_ed25519_secret_key`, `hs_ed25519_public_key`, `hostname`), created on
    first start and kept so the address never changes. Deleting this folder gives
    a new address.
  - `authorized_clients/`: optional `*.auth` files (Tor v3 client authorization).
    If any exist, only those clients can reach the service; if none, anyone with
    the address can reach dropbear (which is still key-only).
  - `README.txt`: what these are (like `ssh/README.txt`).
- At start, in the private runtime folder (`/run/fieldkit/tor/`, 0700):
  - `hs/`: the `HiddenServiceDir`, with keys copied in from `tor/onion/` (0600) and
    `authorized_clients/` copied in.
  - `torrc`: generated each start.
  - pid file.
  - After Tor first creates keys, copy them back to `tor/onion/` on the SD card.
- Tor's `DataDirectory` and its log go in a private folder under `/tmp`
  (`/tmp/fieldkit-tor/`, 0700, created and checked like the runtime folder).
  *Found on the device (2026-12-09):* `/run` is a 512 KB tmpfs on the A30, and
  Tor's data reaches about 8 MB, so it can't live there. `/tmp` is a 249 MB RAM
  tmpfs, also cleared at boot, so the consensus is re-fetched after each boot
  (accepted). Smoke test: bootstrapped in about 21 s, 23 MB resident.
- **Single-onion mode (decided by the user, to cut lag):** the service runs with
  `HiddenServiceSingleHopMode 1` and `HiddenServiceNonAnonymousMode 1`. This
  roughly halves the A30's side of each connection, and the laptop stays
  anonymous. The trade-off, which `docs/REMOTE.md` and the connect screen's help
  must state plainly: the relays the A30 connects through can see the public IP of
  the network it's on, and the service is announced as non-anonymous. In this mode
  Tor uses no guard relays, so nothing besides the onion keys needs to persist.
- `torrc` essentials:
  - `SocksPort 0` (required by single-onion mode; no client use);
  - `HiddenServiceSingleHopMode 1`, `HiddenServiceNonAnonymousMode 1`;
  - `HiddenServiceDir` pointing at the staged copy;
  - `HiddenServicePort <ssh_port> 127.0.0.1:<ssh_port>`;
  - log to a file in `/tmp/fieldkit-tor/` so the app can read bootstrap progress and
    errors;
  - `RunAsDaemon` plus `PidFile`, or the app's own detach, matching how dropbear is
    run.
- Like the SSH host key, the onion secret key sits on the SD card: anyone with the
  card can impersonate the address. Documented, same as the host key today.

### Process management

- Same rules as dropbear: the pid file is read with `read_private_file`, and the
  pid is confirmed as a running `tor` via `/proc/<pid>/cmdline` before signalling.
- `tor_running()`, `tor_start(cfg, err, n)`, `tor_stop()`,
  `tor_status(&pct, &onion, msg)`, plus a cached variant for the status bar (2 s,
  like `sshd_connections_cached`).
- Bootstrap progress and errors come from Tor's log ("Bootstrapped N% (...)",
  clock-skew warnings). A control port is acceptable instead; builder's call.
- Tor runs fully detached, so it survives the app exiting.
- *Designer's call (builder check):* if `tor` exits while remote access is meant to
  be on (a marker file in the runtime folder records that intent), it is restarted:
  by the app while it's open, and by the `--ssh-watch` process after exit. So the
  watcher also runs whenever remote access is on, even with `stop_after_idle = 0`
  (then it only supervises Tor). At most one restart a minute; after 5 failed
  restarts in a row it gives up and records a note shown by `--status` and the
  connect screen.

### SSH session logs over Tor

- Over Tor, `SSH_CLIENT` is `127.0.0.1`. When the client address is loopback and
  Tor is running, the session log header and `--status` say `via Tor` instead of
  the bare address.

### Bundling

- `device/Dockerfile`: add `tor`.
- `device/build.sh`: bundle `tor` with `bundle-tool.sh`. Its libraries (libevent,
  OpenSSL, zlib, zstd, xz) are pulled in by `ldd` and listed for
  `THIRD_PARTY.txt`.
- `device/check-dist.sh`: run `tor --version`.
- Release source bundle: include tor's source like the others.
- QR code: vendor Nayuki's QR Code generator (C, MIT) under `src/` (or
  `third_party/`), noted in README acknowledgements and the licence list. Drawn
  with `gfx` as filled squares at an integer scale with a quiet zone, black on
  white.

### Desktop build

- `tor_start` refuses on the desktop like `sshd_start` ("Tor runs on the device
  only"), but the connect screen, QR rendering and status text are exercised in
  tests and with a fake state (e.g. a debug flag or test hook) for screenshots.

## On-device checks during the build

The builder may SSH into the user's A30 (key-only Field Kit SSH, from the user's
machine) to verify on hardware as each piece lands (decided by the user):
- reading state is fine;
- any test that changes something (blanking the backlight, starting Tor, copying
  a build) is described to the user before it's run, and restores what it changed.

First checks:
- `lcdbl = 0` turns the backlight off and the saved value restores it;
- `tor` runs from the bundled build on kernel 3.4.39, bootstraps, and how much
  memory it uses.

## Docs to update

- New `docs/REMOTE.md`, linked from the README's docs table and `docs/SSH.md`:
  - turning it on;
  - the single-onion trade-off (relays see the network's public IP);
  - laptop setup (`brew install tor` / `apt install tor`, and a `~/.ssh/config`
    entry with `ProxyCommand nc -X 5 -x 127.0.0.1:9050 %h %p`);
  - phone (Orbot plus an SSH app);
  - client authorization;
  - the clock requirement;
  - expected lag;
  - "Tor connects out from the network you're on: check your rules of engagement
    allow it".
- `docs/USAGE.md`: Presets items, status bar, settings table (`[tor]
  start_with_app`, `[display] screen_off_after`).
- `fieldkit.conf`: new keys with comments.
- On-device Help & controls: the Screen off item and the wake rule.
- README: features list, quick start line, responsible-use note on Tor.
- `CHANGELOG.md`.

## Testing

- Unit tests (desktop, CI):
  - screen-off state: the waking press is swallowed (press, hold, release), the
    idle timer fires, and brightness is saved and restored;
  - torrc generation;
  - staging and copy-back of onion keys, including refusing unsafe paths;
  - bootstrap log parsing (percent, done, clock skew, errors);
  - onion hostname validation (56 base32 chars + `.onion`) before display;
  - QR encode of a sample address;
  - `sshd_stop()` also stopping Tor (via a seam);
  - `via Tor` labelling;
  - config parsing of the new keys.
- On-device checklist (`docs/TESTING-ON-DEVICE.md`):
  - `lcdbl` 0 turns the backlight off and the saved value restores it;
  - screen restored after hold-Menu exit and after `kill` over SSH;
  - Tor bootstraps on Wi-Fi with a synced clock and SSH works over the onion from a
    laptop;
  - the address is the same after a reboot;
  - client authorization blocks an unauthorized laptop;
  - Tor stops on idle auto-off and on app exit with "stops";
  - Tor survives app exit with "stays on";
  - memory use of `tor` noted (should be well under 100 MB).

## Left to the builder

- Exact button for "stop remote access" on the connect screen, layout and wrapping
  of the address, QR scale.
- Log parsing vs control port for bootstrap status.
- Where the screen-off state machine lives, and how out-of-band backlight changes
  are detected.
- Fallback brightness when the saved value is 0 or unreadable.
- Exact wording of messages, within the existing style (plain, specific).
- Whether to offer a helper for generating a client-authorization key pair, or
  document the manual recipe only.
