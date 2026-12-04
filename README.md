# A30 Field Kit

A pocket terminal and network checker for the Miyoo A30 running spruceOS, for
**authorised** security work. One app, two modes:

- **Terminal**: a full shell (colours, `vi`, `less`, `top`, `tmux`) with an
  on-screen keyboard driven by the A30's buttons, plus key-only SSH from a laptop
  or phone.
- **Presets**: one-button network checks against the network you're on or a
  target list you wrote in advance. Each one shows the exact command and asks
  before running.

Every preset run and every shell session (on the device and over SSH) is logged
to the SD card with the time, the time source, and network details.

It doesn't do over-the-air Wi-Fi attacks, and the A30 has no hardware for them.

## Install on the A30

1. Build (see below) or use an existing `dist/`.
2. Copy `dist/App/FieldKit` and `dist/App/FieldKitProbe` into the SD card's
   `App/` folder.
3. First run: open **Field Kit Probe** from Apps. The arrow should point up and
   it logs every button press for 20 seconds to `App/FieldKit/probe.log`. If the
   screen is rotated wrongly, or a button does nothing, adjust `[display] rotation`
   or `[buttons]` in `App/FieldKit/fieldkit.conf` using the codes in `probe.log`.
4. Open **Field Kit**.

## Controls

| Button | Keyboard shown | Keyboard hidden |
|---|---|---|
| D-pad | move on keyboard | arrow keys |
| A | type key | - |
| B | backspace | backspace |
| X | space | space |
| Y | Tab | Tab |
| Start | Enter | Enter |
| L1 / R1 | previous / next layer (abc, ABC, keys) | scroll back / forward |
| L2 | Ctrl for the next key | send Ctrl-C |
| R2 | Esc | Esc |
| Select | hide keyboard | show keyboard |
| Menu | switch Terminal / Presets (hold to exit) | same |

The keyboard's bottom row has quick strings (`[quick]` in `fieldkit.conf`). The
**ABC** layer types one capital and drops back to lowercase; its symbols don't.
The **keys** layer has Esc, Tab, Home/End, PgUp/PgDn, ^C ^D ^Z ^L ^R ^A ^E ^U ^W,
F1-F10 and arrows. In Presets mode, Up/Down move, A selects, and B goes back.
**Help & controls** in Presets lists all of this on the device.

**Status bar:** mode tabs, then SSH (when on), RUN/DONE/FAIL for a preset running
or finished in the background, LOG, Wi-Fi signal and IP, battery (blue when
charging, orange or red when low), and the clock (`!` if never synced).

## Presets

Defined in `App/FieldKit/presets.conf`, editable without rebuilding:

| Preset | Target |
|---|---|
| Network info | - |
| Nearby Wi-Fi networks | - |
| Find hosts on this network (`nmap -sn`) | current subnet |
| Common open ports (`nmap --top-ports 100`) | target list |
| Service versions (`nmap -sV`) | target list |
| Reachability and route (`ping`, `traceroute`) | one target |
| DNS lookup (`nslookup`) | one target |
| HTTP headers (`curl -I`) | one target |

- **Target lists** are `.txt` files in `App/FieldKit/targets/`, one IP, CIDR range
  or hostname per line, `#` for comments. A file with any invalid line is refused
  as a whole, and the message names the line.
- **Current subnet** comes from the Wi-Fi address. Anything larger than /22 is
  refused; to scan a bigger range, put it in a target list.
- **One target** is picked from your target lists, the router, or the hosts the
  last "Find hosts" run found on this network.
- After **Find hosts**, press **Y** to save the hosts as
  `targets/found-<subnet>.txt`, ready for Common open ports and Service versions.
- On any results screen, **X** runs the same check again. A check keeps running if
  you switch to the terminal.
- Each check shows its last result this session (✓ ok, or the exit status).
- Values are never pasted into the command text. `{target}` becomes `"${FK_TARGET}"`,
  an environment variable set for that run. Values also only ever contain letters,
  digits and `. _ - /` (target files with other characters in their names are
  skipped), so even a command that hands them to another shell (`sh -c`, `eval`,
  `watch`) can't run them as code. The confirm screen and the log show the
  command and each value. A placeholder inside single quotes is refused. Other
  braces such as `awk '{print $1}'` and `${VAR}` are left alone. Long commands
  scroll on the confirm screen.

## Logs

Read them on the device under Presets, then **View logs** (newest first). Up/Down
scroll by line, L1/R1 by page, L2/R2 jump to the top/end, Left/Right pan wide lines.

- Presets: `App/FieldKit/logs/YYYYMMDD-HHMMSS-<preset>.log`
- Shell sessions: `App/FieldKit/logs/sessions/...-device.log` and `...-ssh.log`
  (plain text; for full-screen programs only the final screen is kept)
- One-off SSH commands (`ssh host 'cmd'`): `logs/sessions/...-ssh-cmd.log`, with
  their output (the first 2 MB; a note records how much more there was)
- File transfers (scp, sftp, rsync): only the command is written, to
  `logs/sessions/ssh-commands.log`; the file data isn't recorded
- Logs never overwrite each other. A second log in the same second gets `-2`, `-3`
  and so on.

Each log starts with a header like this:

```
# FieldKit preset
time: 2026-12-03T23:15:02-0500 (source: ntp pool.ntp.org)
interface: wlan0 192.168.1.23/24 gw 192.168.1.1
ssid: LabNet
preset: findhosts
command: nmap -sn -oG '/mnt/SDCARD/App/FieldKit/state/last-findhosts.gnmap' '192.168.1.0/24'
targets: 192.168.1.0/24
---
...output...
--- exit 0 (4.2s)
```

**Time source.** The app syncs the clock over NTP when it starts and whenever
Wi-Fi connects. SSH session logs record the same time source. You can also set it by hand under Presets, then Set clock. If it
was never synced, logs say `unsynced` and the confirm screen warns you. Turn
session logging off with `[logging] sessions = no`.

## SSH

1. Put your public key in `App/FieldKit/ssh/authorized_keys`.
2. In Presets, choose **SSH: off** to start it. Or, from a shell:
   `fieldkit --ssh-start` / `fieldkit --ssh-stop`.
3. Connect with `ssh -p 2222 root@<device ip>`. spruceOS's own SSH stays on port 22.

`scp` (including OpenSSH 9's default SFTP mode), `sftp` and `rsync` work.
Password logins are disabled. The server stops when you leave the app, unless
`[ssh] keep_running = yes`.

Dropbear refuses keys in any folder that is group- or world-writable, all the way
up to `/`. Field Kit therefore copies them to `/run/fieldkit/keys` (or
`/var/run`, or `/dev`), because the SD card reports every file as writable.

## Build

Requirements: macOS with Homebrew `sdl2`, plus Docker Desktop (it runs the
ARMv7 build under emulation).

```sh
make test      # unit tests (macOS)
make asan      # hostile terminal-input tests under AddressSanitizer
make ubsan-arm # the same on 32-bit ARMv7 with signed-overflow trapping (Docker)
make mac       # desktop build: ./build/fieldkit --app-dir sdcard/FieldKit
make dist      # device build -> dist/App/FieldKit, dist/App/FieldKitProbe
make check-dist  # run every bundled command once in an ARMv7 container
```

The Mac build maps keys to A30 buttons: arrows are the D-pad, X=A, Z=B, S=X, A=Y,
Q=L1, W=R1, 1=L2, 2=R2, Return=Start, Right Shift=Select, Esc=Menu. Press F1 to
switch to typing directly. Debug flags: `--presets`, `--press a,down,a`,
`--type 'ls\r'`, and `--screenshot out.bmp --after 2000`.

**Layout of the device build:**
- `fieldkit` is a static ARMv7 binary.
- `bin/busybox` plus about 80 command wrappers (`sh`, `ip`, `ping`, `grep`, `awk`,
  `tar`, `nc`, `whois` and more). Anything else busybox has is `busybox <name>`.
- nmap, curl, tmux, rsync, dropbear and sftp-server are Alpine binaries run through the bundled musl
  loader (`lib/ld-musl-armhf.so.1`), via wrapper scripts in `bin/`, so nothing
  depends on the A30's own libc.

The vendored libvterm 0.3.3 carries four memory-safety fixes. They're marked
`FieldKit patch`, and `tests/test_vterm_hostile.c` covers each one. Re-apply them
if you upgrade libvterm.

## On-device checklist

Verified so far: macOS (unit tests and screenshots), plus ARMv7 Linux containers
(Alpine, and Debian/glibc with the SD layout mounted at `/mnt/SDCARD`). Still to
check on the A30 itself:

- [ ] Field Kit Probe: the arrow points up and `probe.log` lists every button.
- [ ] Field Kit opens over spruceOS and returns to the menu cleanly when you hold Menu.
- [ ] Terminal: typing with the keyboard, Select hides and shows it (the shell
      redraws), `vi`, `less` and `top` work, and L1/R1 scroll back.
- [ ] A session log appears in `logs/sessions/` with a header and footer.
- [ ] The clock syncs over NTP once Wi-Fi is up (no `!` after the time in the
      status bar), and Set clock works.
- [ ] Each preset runs. Find hosts saves hosts, and they show up as single targets.
- [ ] A target list with a bad line is refused, and a /16 network is refused for
      Find hosts.
- [ ] SSH key login on port 2222 works, a password login is refused, and a
      transcript is saved.
- [ ] After exit, no `nmap` or `dropbear` is still running (`ps` over spruceOS's
      SSH), unless `keep_running = yes`.
