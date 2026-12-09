# Building and testing

## Requirements

- a C compiler and `make`;
- SDL2 for the desktop build: `brew install sdl2` on macOS, `libsdl2-dev` on
  Debian/Ubuntu, `sdl2-dev` on Alpine;
- Docker for the device build, which runs the ARMv7 build under emulation.

The tests run on macOS and on Linux with glibc or musl. CI runs all three.

## Make targets

```sh
make test        # unit and integration tests
make asan        # hostile terminal-input tests under AddressSanitizer
make ubsan-arm   # the same on 32-bit ARMv7 with signed-overflow trapping (Docker)
make desktop     # desktop build (SDL2): ./build/fieldkit --app-dir sdcard/FieldKit
make dist        # device build -> dist/App/FieldKit, dist/App/FieldKitProbe
make check-dist  # run every bundled command once in an ARMv7 container
make check-extra # functional checks: python3, git, tcpdump, ssh, alpine
make sources     # source for the bundled GPL/LGPL/NPSL packages -> dist/sources
make release     # zip, source tarball and SHA256SUMS in dist/ (after dist and sources)
```

`make dist` starts by deleting `dist/`, release archives included.

## The desktop build

The desktop build runs the whole app in a window and maps keys to A30 buttons:

| Key | Button | Key | Button |
|---|---|---|---|
| arrows | D-pad | Q / W | L1 / R1 |
| X | A | 1 / 2 | L2 / R2 |
| Z | B | Return | Start |
| S | X | Right Shift | Select |
| A | Y | Esc | Menu |

Press F1 to switch to typing directly.

Debug flags:
- `--presets` starts in Presets mode.
- `--press a,down,a` presses buttons, 300 ms apart.
- `--type $'ls\r'` types into the terminal (`\r` is Enter).
- `--screenshot out.bmp --after 2000` saves the screen after 2 seconds and exits.

## Layout of the device build

- `fieldkit` is a static ARMv7 binary. `bin/fieldkit` puts it on the shell's
  PATH.
- `bin/busybox`, plus about 80 command wrappers (`sh`, `ip`, `ping`, `grep`,
  `awk`, `tar`, `nc`, `whois` and more).
- **Alpine binaries:** nmap, curl, tmux, rsync, dropbear, sftp-server, tcpdump,
  socat and mke2fs. Wrapper scripts in `bin/` run them through the bundled musl
  loader (`lib/ld-musl-armhf.so.1`), so nothing depends on the A30's own libc.
- **python3 and git** re-run their own programs, so the wrapper approach doesn't
  work for them:
  - their files carry the loader's absolute path on the card
    (`/mnt/SDCARD/App/FieldKit/lib/...`);
  - they find their libraries relative to themselves;
  - so the app must stay in `App/FieldKit` for them to work.
- `make check-extra` runs its checks in a glibc ARMv7 container with no musl on
  the system, like the A30:
  - python3, including `ssl`, `sqlite3` and subprocesses;
  - git, local and over https;
  - tcpdump, socat, and ssh against a local SSH server;
  - the whole `alpine` cycle.

## Vendored libvterm

The vendored libvterm 0.3.3 carries four memory-safety fixes. They're marked
`FieldKit patch`, and `tests/test_vterm_hostile.c` covers each one. Re-apply them
if you upgrade libvterm.

## Releasing

See [RELEASING.md](RELEASING.md).
