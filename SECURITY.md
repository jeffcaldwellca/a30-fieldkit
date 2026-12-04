# Security policy

## Reporting a vulnerability

Please report vulnerabilities in Field Kit itself privately, through GitHub's
**Report a vulnerability** button on this repository's Security tab, not as a
public issue. Include the version (`fieldkit --version`), what you did and what
happened. You should get a reply within a week.

In scope:
- the `fieldkit` binary: terminal emulation (including the patched libvterm),
  the presets runner, target and config parsing, the SSH log-shell and log files
- the device build scripts and the wrappers they generate

Out of scope:
- vulnerabilities in the bundled third-party programs (nmap, busybox, dropbear,
  curl, tmux, rsync, OpenSSH sftp-server). Report those upstream; a new Field Kit
  release will pick up fixed Alpine packages.
- spruceOS or the A30's firmware.

## Supported versions

Only the latest release gets fixes.

## Design notes

- SSH accepts public keys only, on port 2222, and every login runs through the
  logging shell.
- Preset values never become part of the command text: they're passed as
  environment variables and restricted to letters, digits and `. _ - /`.
- The device has no user separation: anything running on it can read the logs on
  the SD card. Treat the SD card as sensitive once you've used it on an
  engagement.
