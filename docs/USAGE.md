# Using Field Kit

Field Kit has two modes. Press **Menu** to switch between them, and hold **Menu**
to exit. **Help & controls** in Presets shows all of this on the device.

- [Controls](#controls)
- [Status bar](#status-bar)
- [Presets](#presets)
- [Running presets from a shell](#running-presets-from-a-shell)
- [Logs](#logs)
- [Time source](#time-source)
- [Settings](#settings)

For SSH, see [SSH.md](SSH.md), and for Tor, [REMOTE.md](REMOTE.md). For the bundled tools and `alpine`, see
[SOFTWARE.md](SOFTWARE.md).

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

- **Quick strings:** the keyboard's bottom row (`[quick]` in `fieldkit.conf`, up
  to 8).
- **ABC layer:** types one capital, then drops back to lowercase. Its symbols
  don't drop back.
- **keys layer:** Esc, Tab, Home/End, PgUp/PgDn, ^C ^D ^Z ^L ^R ^A ^E ^U ^W,
  F1-F10 and the arrows.
- **In Presets:** Up/Down move, A selects and B goes back.
- **Screen off:** choose **Screen off** in Presets, or set `[display] screen_off_after`
  to turn it off by itself after that many minutes without a button press.
  - Field Kit, SSH and anything running keep going.
  - Any button turns the screen back on, and that press does nothing else: it
    isn't typed, and it doesn't switch modes or exit. Holding it doesn't repeat.
  - Field Kit puts the screen back to its saved brightness when you leave.

## Status bar

From left to right:
- the mode tabs;
- SSH, when it's on, with the number of connected clients in brackets;
- TOR, when remote access is on: dim while connecting, light blue when the
  address is ready, red if it stopped with a note;
- RUN, DONE or FAIL for a preset running or finished in the background;
- LOG when session logging is on;
- Wi-Fi signal and IP address;
- battery (blue when charging, orange or red when low);
- the clock, with `!` if it was never synced.

## Presets

Presets are defined in `App/FieldKit/presets.conf` and can be edited without
rebuilding. These are the ones that ship:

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

Each check shows the exact command and its values, and asks before it runs.

Below the checks, the list has these items:

| Item | What it does |
|---|---|
| **SSH: off** / **SSH: on** | start or stop the SSH server (see [SSH.md](SSH.md)) |
| **SSH after exit: stops** / **stays on** | whether SSH keeps running after you leave Field Kit |
| **Remote (Tor): off** / **connecting 40%** / **on** | turn on remote access over Tor and open the connect screen: address, QR code and an `ssh` command. **X** stops it. See [REMOTE.md](REMOTE.md) |
| **Screen off** | turn the screen off; any button wakes it |
| **Sync clock (NTP)**, **Set clock** | set the clock (see [Time source](#time-source)) |
| **View logs** | read preset logs and shell transcripts |
| **Help & controls** | the controls, on the device |

### Targets

- **Target lists** are `.txt` files in `App/FieldKit/targets/`:
  - one IP, CIDR range or hostname per line, with `#` for comments;
  - a file with any invalid line is refused as a whole, and the message names
    the line;
  - files whose names use characters other than letters, digits and `. _ -` are
    skipped.
- **Current subnet** comes from the Wi-Fi address. Anything larger than /22 is
  refused. To scan a bigger range, put it in a target list.
- **One target** is picked from your target lists, the router, or the hosts the
  last "Find hosts" run found on this network.

### Results

- After **Find hosts**, press **Y** to save the hosts as
  `targets/found-<subnet>.txt`, ready for Common open ports and Service versions.
- On any results screen, **X** runs the same check again.
- A check keeps running if you switch to the terminal. The status bar shows its
  progress.
- Each check shows its last result this session: ✓ for ok, or the exit status.

### How values reach commands

Values are never pasted into the command text:
- `{target}` becomes `"${FK_TARGET}"`, an environment variable set for that run.
  The other placeholders are `{subnet}`, `{targets_file}`, `{hosts_out}` and
  `{iface}`.
- Values only ever contain letters, digits and `. _ - /`. So even a command that
  hands them to another shell (`sh -c`, `eval`, `watch`) can't run them as code.
- A placeholder inside single quotes is refused.
- Other braces, such as `awk '{print $1}'` and `${VAR}`, are left alone.
- The confirm screen and the log show the command and each value. Long commands
  scroll on the confirm screen.

## Running presets from a shell

The same checks run from the terminal or over SSH, for example while the A30 is
running a game. They go through the same steps as the Presets screen:
- the same scope limits;
- the same targets on offer;
- the confirm step;
- the same log.

```sh
fieldkit --list                          # the presets and what each one targets
fieldkit --run findhosts                 # shows the command and values, asks "Run it? [y/N]"
fieldkit --run ports --target lab        # a target list from targets/ (lab.txt)
fieldkit --run dns --target 10.0.0.5     # one target: from a list, the router or found hosts
fieldkit --save-found                    # last Find hosts results -> targets/found-<subnet>.txt
fieldkit --status                        # SSH on or off, who is connected, remote access
fieldkit --tor-start                     # turn on remote access over Tor (starts SSH too)
fieldkit --tor-stop                      # turn it off
```

- Leaving out `--target` lists the values the check accepts. Anything else is
  refused, the same as on the screen.
- Without a terminal, e.g. `ssh a30 'fieldkit --run …'`, add `--yes` to run
  without asking.
- Ctrl-C cancels the check, and the log records it as cancelled.
- The exit status is the check's own, or 130 if cancelled.
- Output is printed without terminal control sequences, so a hostile banner or
  HTTP header can't act on your terminal.

## Logs

Every preset run and every shell session, on the device and over SSH, is logged
to the SD card:

| What | Where |
|---|---|
| Preset runs | `App/FieldKit/logs/YYYYMMDD-HHMMSS-<preset>.log` |
| Shell sessions | `logs/sessions/...-device.log` and `...-ssh.log` |
| One-off SSH commands (`ssh host 'cmd'`) | `logs/sessions/...-ssh-cmd.log` |
| File transfers (scp, sftp, rsync) | `logs/sessions/ssh-commands.log` |

- **Shell sessions** are plain text. For full-screen programs (`vi`, `top`) only
  the final screen is kept.
- **One-off SSH commands** are logged with their output: the first 2 MB, plus a
  note of how much more there was.
- **File transfers:** only the command is written; the file data isn't recorded.
- **Logs never overwrite each other.** A second log in the same second gets
  `-2`, `-3` and so on.

Read them on the device under Presets, then **View logs** (newest first):
- Up/Down scroll a line at a time, and L1/R1 a page.
- L2/R2 jump to the top or end.
- Left/Right pan along wide lines.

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

To stop saving shell transcripts, set `[logging] sessions = no`. Preset runs are
always logged.

Logs contain the networks and hosts you worked on. Treat the SD card as
sensitive once you've used it on an engagement.

## Time source

- The app syncs the clock over NTP when it starts and whenever Wi-Fi connects.
- You can also set it by hand: Presets, then **Set clock**.
- Every log header records where the time came from: `ntp` with the server,
  `manual`, or `unsynced`.
- SSH session logs use the same time source as the app.
- If the clock was never synced, logs say `unsynced` and the confirm screen
  warns you.

## Settings

`App/FieldKit/fieldkit.conf`:

| Section | Key | Default | What it does |
|---|---|---|---|
| `[display]` | `rotation` | `270` | rotation from the app's 640x480 canvas to the screen: 0, 90, 180 or 270 |
| `[display]` | `screen_off_after` | `0` | turn the screen off after this many minutes without a button press (0 = never) |
| `[network]` | `interface` | `wlan0` | the Wi-Fi interface |
| `[logging]` | `sessions` | `yes` | save a transcript of every shell session |
| `[ssh]` | `port` | `1337` | Field Kit's SSH port (spruceOS's own uses 22) |
| `[ssh]` | `keep_running` | `no` | keep SSH running after leaving the app (also set in Presets) |
| `[ssh]` | `stop_after_idle` | `120` | minutes with nobody connected before SSH turns itself off; `0` = never |
| `[tor]` | `start_with_app` | `no` | start remote access over Tor (and SSH) whenever Field Kit opens (see [REMOTE.md](REMOTE.md)) |
| `[time]` | `ntp_server` | `pool.ntp.org` | NTP server |
| `[terminal]` | `shell` | bundled `sh` | the shell for the terminal and SSH |
| `[quick]` | `1` to `8` | | the keyboard's quick strings |
| `[buttons]` | `up`, `a`, `menu`... | spruceOS's A30 codes | Linux key codes; Field Kit Probe logs the codes it sees |
| `[input]` | `grab` | `yes` | take the buttons exclusively while Field Kit runs |
