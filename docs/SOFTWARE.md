# Software on the device

## Bundled

The terminal has about 80 busybox commands, plus:
- network tools: `nmap`, `curl`, `tcpdump`, `socat`;
- remote access: `ssh` (dropbear's client), `scp`, `rsync`;
- editors: `vi` (busybox) and `nano`;
- `tmux`;
- `python3` (3.12 with its standard library) and `git`;
- `mke2fs`.

Anything else busybox has runs as `busybox <name>`. Pure-Python packages can be
added with `python3 -m ensurepip`, then `python3 -m pip install <pkg>`.

## Anything else: `alpine`

The A30 has no package manager, so Field Kit can keep a full Alpine Linux system
in one image file on the SD card, with `apk`:

```sh
alpine setup        # once, on Wi-Fi: downloads Alpine's 3 MB base system and
                    # creates App/FieldKit/alpine/alpine.img (2 GB; alpine setup 4000 for more)
alpine              # a shell inside Alpine; "exit" comes back
alpine apk add htop iperf3 bind-tools   # or run one command inside
alpine status | alpine umount | alpine remove
```

- The SD card is visible inside at `/mnt/SDCARD`.
- Sessions inside Alpine are logged like any other terminal session.
- Each Field Kit build pins the base system's checksum and checks it before
  unpacking.
- It needs the A30's kernel to support loop devices and ext4 (or ext2).
  `alpine setup` checks, and says so if not.
