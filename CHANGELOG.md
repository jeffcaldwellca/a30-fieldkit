# Changelog

All notable changes are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow
[Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added
- Remote access over Tor: SSH reachable from anywhere through an onion service,
  with no account or port forwarding.
  - Presets: **Remote (Tor)** starts it and shows the address, a QR code and an
    `ssh` command. The status bar shows **TOR**.
  - `fieldkit --tor-start` and `--tor-stop`, and Tor in `fieldkit --status`.
  - `[tor] start_with_app` starts it whenever Field Kit opens.
  - The address stays the same: it's kept in `App/FieldKit/tor/onion/` on the SD
    card. `tor/authorized_clients/` limits who can connect.
  - Tor follows SSH: it stops when SSH stops, and is restarted if it dies.
  - SSH session logs from Tor clients say `via Tor`.
  - See [docs/REMOTE.md](docs/REMOTE.md). Tor runs in single-onion mode, so relays
    can see the network's public IP.
- Presets: **Screen off** turns the screen off while everything keeps running.
  Any button wakes it, and that press does nothing else. `[display]
  screen_off_after` turns it off after that many minutes without a button press.

## [0.2.1] - 2026-12-08

### Added
- `nano`, as an easier editor than `vi`. It uses the bundled terminfo, so it
  works in the on-device terminal and over SSH.

## [0.2.0] - 2026-12-08

Tested on a Miyoo A30 running spruceOS.

### Added
- Presets: **SSH after exit** switches whether the SSH server keeps running after
  you leave Field Kit (for example, to play a game), without editing
  `fieldkit.conf` by hand. The choice applies right away and is saved to
  `[ssh] keep_running`.
- `fieldkit --list`, `fieldkit --run ID [--target VALUE] [--yes]` and
  `fieldkit --save-found` run the presets from a shell or over SSH, with the
  same scope limits, confirm step and logs as the Presets screen.
- SSH turns itself off after `[ssh] stop_after_idle` minutes (default 120) with
  nobody connected.
- `fieldkit --status`, the SSH item in Presets and the status bar show how many
  SSH clients are connected.
- `fieldkit --run` prints command output without terminal control characters,
  so a hostile banner or HTTP header can't act on the SSH client's terminal.
- Docs: what spruceOS's sleep and in-game settings do to SSH while you play.
- Docs: a shorter README, with guides in `docs/` (usage, SSH, bundled software,
  building, on-device testing) and a settings reference.

### Fixed
- `fieldkit` is now on the shell's PATH (`bin/fieldkit`), so the
  `fieldkit --ssh-start` the README describes works.

## [0.1.0] - 2026-12-04

First public release. Tested on a Miyoo A30 running spruceOS, with the desktop
build (macOS and Linux) and in ARMv7 Linux containers.

### Added
- Terminal mode: a full shell on libvterm with colours, scrollback and the
  alternate screen, plus an on-screen keyboard (abc, ABC and keys layers, Ctrl
  and Esc, quick-string row) driven by the A30's buttons.
- Presets mode: eight one-button network checks (network info, nearby Wi-Fi,
  find hosts, common ports, service versions, reachability, DNS, HTTP headers),
  defined in `presets.conf`. Each shows the exact command and its values before
  running.
- Scope limits: "current subnet" is refused above /22, target lists are
  validated line by line, and values reach commands only as environment
  variables drawn from a safe character set.
- Find hosts results can be saved as a target list and reused for single-target
  checks.
- Key-only SSH (dropbear, port 1337) with scp, sftp and rsync support.
- Logging of every preset run and every shell session, on the device and over
  SSH, with the time source and network details in each header. On-device log
  viewer.
- Clock sync over NTP on start and on Wi-Fi connect, plus manual clock setting.
- Status bar with SSH, background-check status, Wi-Fi signal, IP, battery and
  clock.
- Field Kit Probe app to check screen rotation and button codes.
- Desktop build (SDL2) for macOS and Linux, with the test suite running on
  macOS, Linux/glibc and Linux/musl in CI.
- Device build: static ARMv7 binary plus busybox, nmap, curl, tmux, rsync,
  dropbear, sftp-server, python3, git, tcpdump, socat and mke2fs, bundled with
  their own musl loader.
- `alpine`: a full Alpine Linux system with `apk`, kept in an image file on the SD
  card and entered with chroot. Created on the device from Alpine's base system,
  whose checksum is pinned in each build.
- `ssh` command (dropbear's client), and git server commands so repositories on
  the device can be cloned over SSH.

### Security
- Four memory-safety fixes to the vendored libvterm 0.3.3 (CSI argument
  overflow, negative C1 width, REP loop, UTF-8 off-by-one), each covered by a
  hostile-input test under ASan and ARMv7 UBSan.

[Unreleased]: ../../compare/v0.2.1...HEAD
[0.2.1]: ../../compare/v0.2.0...v0.2.1
[0.2.0]: ../../compare/v0.1.0...v0.2.0
[0.1.0]: ../../releases/tag/v0.1.0
