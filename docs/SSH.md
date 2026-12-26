# SSH

Field Kit runs its own key-only SSH server (dropbear) on **port 1337**.
spruceOS's own SSH stays on port 22. Every login goes through the same logging
shell as the on-device terminal.

## Set up

1. Put your public key in `App/FieldKit/ssh/authorized_keys`.
2. Start the server: in Presets, choose **SSH: off**, or from a shell run
   `fieldkit --ssh-start`.
3. Connect from your laptop or phone:

   ```sh
   ssh -p 1337 root@<device ip>
   ```

- Password logins are disabled.
- `scp` (including OpenSSH 9's default SFTP mode), `sftp` and `rsync` work.
- To stop the server, choose **SSH: on** in Presets, or run `fieldkit --ssh-stop`.
- `fieldkit --status` shows whether SSH is on, how many clients are connected
  and their addresses. The SSH item in Presets also shows the count.

## From anywhere

To reach SSH from outside this network, without port forwarding or an account,
use Tor. See [REMOTE.md](REMOTE.md).

## Keeping SSH running after you leave the app

By default, the server stops when you leave Field Kit. To keep it running, for
example so you can log in while the A30 plays a game:

1. In Presets, choose **SSH after exit: stops** to switch it to **stays on**.
   This applies straight away and is saved as `[ssh] keep_running` in
   `fieldkit.conf`.
2. Start SSH, then hold **Menu** to exit and start your game.

Your SSH sessions keep running. The on-device terminal and any preset running on
the screen end when the app closes. Over SSH, `fieldkit --run` runs presets
with the same checks and logs as the screen (see
[USAGE.md](USAGE.md#running-presets-from-a-shell)).

## Turning itself off

Either way, SSH turns itself off once nobody has been connected for 2 hours, so
a forgotten server doesn't stay open:
- The setting is `[ssh] stop_after_idle = 120`, in minutes. `0` keeps it on
  until you stop it.
- Time asleep counts.
- `fieldkit --status` says when SSH last turned itself off.

## SSH while you play

SSH staying up while a game runs is tested on an A30. The details below come
from spruceOS's source (checked 2026-12-08):

- **Sleep** (a short press of the power button) suspends the whole A30, so SSH
  can't be reached until it wakes. By default spruceOS then turns the A30 off
  after 5 minutes asleep ("Shutdown after sleeping").
- **Disable Wi-Fi in game** (spruceOS Battery Settings, off by default) turns
  Wi-Fi off while a game runs. Leave it off if you want SSH during games.
- **Idle power-off in game** (off by default) only counts button presses. If you
  turn it on, a game left alone while you work over SSH turns the A30 off.
- **Turning spruceOS's own SSH off doesn't affect Field Kit's.** spruceOS stops
  its server by name (`dropbearmulti`) and by port 22. Field Kit's runs under a
  different name, on port 1337.
- **No start at boot.** spruceOS has no supported way for an app to start
  something at boot, so open Field Kit once after each boot to start SSH.

## Where the keys go

Dropbear refuses keys in any folder that is group- or world-writable, all the
way up to `/`. The SD card reports every file as writable, so Field Kit copies
the keys to `/run/fieldkit/keys` (or `/var/run`, or `/dev`) before starting the
server.
