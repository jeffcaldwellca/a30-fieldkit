# Testing on a real A30

Field Kit is tested on a Miyoo A30 running spruceOS: everything on this list
works, in both 0.1.0 and the current version. It's also tested with the desktop
build on macOS and Linux (unit tests, run in CI on every push), and in ARMv7
Linux containers: Alpine, and Debian/glibc with the SD card layout mounted at
`/mnt/SDCARD`.

Use this list to check a new release or a change on your own A30. If something
fails, or you've run it on a different spruceOS version,
[open a hardware report](../../../issues/new?template=hardware_report.yml).
Include your spruceOS version, and `App/FieldKit/probe.log` if buttons or
rotation are wrong.

## Checklist

- [ ] Field Kit Probe: the arrow points up and `probe.log` lists every button.
- [ ] Field Kit opens over spruceOS and returns to the menu cleanly when you hold
      Menu.
- [ ] Terminal: typing with the keyboard works, Select hides and shows it (the
      shell redraws), `vi`, `less` and `top` work, and L1/R1 scroll back.
- [ ] A session log appears in `logs/sessions/` with a header and footer.
- [ ] The clock syncs over NTP once Wi-Fi is up (no `!` after the time in the
      status bar), and Set clock works.
- [ ] Each preset runs. Find hosts saves hosts, and they show up as single
      targets.
- [ ] A target list with a bad line is refused, and a /16 network is refused for
      Find hosts.
- [ ] SSH key login on port 1337 works, a password login is refused, and a
      transcript is saved.
- [ ] With **SSH after exit: stays on**, SSH still answers while a game runs,
      `fieldkit --status` over SSH shows 1 connected, and the setting is saved in
      `fieldkit.conf` on the SD card.
- [ ] `fieldkit --run findhosts` over SSH asks first, runs and writes a log. SSH
      turns itself off after `stop_after_idle` minutes with nobody connected.
- [ ] After exit, no `nmap` or `dropbear` is still running (`ps` over spruceOS's
      SSH), unless `keep_running = yes`.
- [ ] `python3`, `git clone https://...` and `tcpdump -i wlan0 -c 5` work.
- [ ] `alpine setup` creates the image (or explains what the kernel lacks), and
      `alpine apk add htop` then `alpine htop` work.

Before posting logs, remove anything you don't want public: IP addresses,
network names, hostnames.
