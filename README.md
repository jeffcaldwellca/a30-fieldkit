# A30 Field Kit

[![CI](https://github.com/jeffcaldwellca/a30-fieldkit/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/jeffcaldwellca/a30-fieldkit/actions/workflows/ci.yml)
[![Latest release](https://img.shields.io/github/v/release/jeffcaldwellca/a30-fieldkit?sort=semver)](https://github.com/jeffcaldwellca/a30-fieldkit/releases)
[![Licence: MIT](https://img.shields.io/badge/licence-MIT-blue)](LICENSE)
[![Device: Miyoo A30 with spruceOS](https://img.shields.io/badge/device-Miyoo%20A30%20%C2%B7%20spruceOS-orange)](https://github.com/spruceUI/spruceOS)

A pocket terminal and network checker for the **Miyoo A30** handheld running
[spruceOS](https://github.com/spruceUI/spruceOS), built for **authorised**
security work.

<p align="center">
  <img src="docs/images/term.png" width="400" alt="Terminal mode with the on-screen keyboard">
  <img src="docs/images/presets.png" width="400" alt="Presets mode listing the network checks">
</p>

Field Kit is one app with two modes:

- **Terminal:**
  - a full shell (colours, `vi`, `nano`, `less`, `top`, `tmux`, `python3`,
    `git`) with an on-screen keyboard driven by the A30's buttons;
  - key-only SSH from a laptop or phone, which can keep running while you play a
    game;
  - remote access over Tor, so you can SSH in from anywhere with no account or
    port forwarding;
  - a full Alpine Linux, with `apk`, one command away.
- **Presets:** one-button network checks against the network you're on, or
  against a target list you wrote in advance. Each one shows the exact command
  and asks before it runs. The same checks run from a shell or over SSH.

Every preset run and every shell session, on the device and over SSH, is logged
to the SD card. Each log records the time, where the time came from, and the
network details, ready to drop into a report.

Field Kit doesn't do over-the-air Wi-Fi attacks, and the A30 has no hardware for
them: 2.4 GHz Wi-Fi only, and no Bluetooth, NFC, RFID, IR or sub-GHz radio.

> [!NOTE]
> **Early release.** Field Kit is tested on a Miyoo A30 running spruceOS, as well
> as in the desktop build and ARMv7 Linux containers. It's young, so bug reports
> from your own setup are very welcome.

## Responsible use

Only scan or connect to networks and hosts you own or have written permission to
test. Network scanning without authorisation is illegal in many places.

Field Kit keeps scans small by default: nothing larger than a /22 unless you
write the range into a target list. It also records everything it runs. You're
still responsible for how you use it.

Remote access over Tor connects out from the network you're on, and relays can
see that network's public IP. Check your rules of engagement allow it first.

## Install

1. Download `fieldkit-<version>-miyoo-a30.zip` from [Releases](../../releases)
   and check it against `SHA256SUMS`. Or [build it yourself](docs/BUILDING.md).
2. Unzip it and copy `App/FieldKit` and `App/FieldKitProbe` into the SD card's
   `App/` folder.
3. On the A30, open **Field Kit Probe** from Apps.
   - The arrow should point up.
   - For 20 seconds, it logs every button press to `App/FieldKit/probe.log`.
   - If the screen is rotated wrongly, or a button does nothing, set
     `[display] rotation` or `[buttons]` in `App/FieldKit/fieldkit.conf`, using
     the codes in `probe.log`.
4. Open **Field Kit**.

## Quick start

- **Switch modes:** press **Menu**. Hold it to exit.
- **Type:** D-pad and **A** on the on-screen keyboard. **Start** is Enter, and
  **Select** hides the keyboard. All the controls are in
  [docs/USAGE.md](docs/USAGE.md#controls), and on the device under **Help &
  controls**.
- **Run a check:** in Presets, choose one (e.g. **Find hosts on this network**),
  read the command and press **A** to run it.
- **Target lists:** put `.txt` files in `App/FieldKit/targets/`, one IP, range
  or hostname per line.
- **SSH in:**
  1. Put your public key in `App/FieldKit/ssh/authorized_keys`.
  2. Choose **SSH: off** in Presets to start it.
  3. Connect with `ssh -p 1337 root@<device ip>`.
- **SSH from anywhere:** choose **Remote (Tor)** in Presets, then see
  [docs/REMOTE.md](docs/REMOTE.md).
- **Screen off:** choose **Screen off** in Presets. Any button wakes it.
- **From a shell:** `fieldkit --list`, `fieldkit --run findhosts`,
  `fieldkit --status`.

## Documentation

| Guide | What's in it |
|---|---|
| [Using Field Kit](docs/USAGE.md) | controls, presets and target lists, running checks from a shell, logs, the clock, settings |
| [SSH](docs/SSH.md) | setup, keeping SSH running while you play, auto-off, what spruceOS does during games |
| [Remote access over Tor](docs/REMOTE.md) | turning it on, laptop and phone setup, client authorization, what it costs |
| [Software on the device](docs/SOFTWARE.md) | bundled tools, Alpine Linux with `apk` |
| [Building and testing](docs/BUILDING.md) | build, tests, the desktop build, how the device build is laid out |
| [Testing on a real A30](docs/TESTING-ON-DEVICE.md) | the hardware checklist |
| [Design notes](docs/DESIGN.md) | goals, anti-goals and how it fits together |
| [Changelog](CHANGELOG.md) | what changed in each release |

## Contributing

Bug reports from your own A30, especially on other spruceOS versions, are the
most useful contributions right now. See [CONTRIBUTING.md](CONTRIBUTING.md) for how to
report them and how to send changes. New presets are welcome if they stay within
the project's scope: checks against networks and hosts the user is authorised to
test.

## Security

Please report vulnerabilities in Field Kit privately, through this repository's
Security tab, not in a public issue. See [SECURITY.md](SECURITY.md) for what's in
scope.

## Licence

Field Kit is released under the [MIT Licence](LICENSE).

The device build bundles third-party programs under their own licences: busybox,
rsync and tor under the GPL, nmap under the NPSL, and others. Every build includes
`App/FieldKit/THIRD_PARTY.txt`, which lists each package, its version and its
licence. Each release includes the corresponding source.

## Acknowledgements

- [libvterm](https://www.leonerd.org.uk/code/libvterm/) (MIT) for terminal
  emulation. It's vendored with four memory-safety fixes.
- [qrcodegen](https://github.com/nayuki/QR-Code-generator) by Project Nayuki
  (MIT) for the QR code of the Tor address.
- The [Spleen](https://github.com/fcambus/spleen) font by Frederic Cambus
  (BSD 2-Clause).
- [Tor](https://www.torproject.org/) for remote access, bundled from Alpine's
  `tor` package (BSD-3-Clause AND GPL-3.0-only).
- [spruceOS](https://github.com/spruceUI/spruceOS), whose source documents the
  A30's buttons, display and app format.
- [Alpine Linux](https://alpinelinux.org/), whose packages provide nmap, curl,
  dropbear, tmux and the other bundled tools.

Miyoo and spruceOS are not affiliated with this project.
