# Tor Remote Access and Screen Off Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let Field Kit blank the A30's screen while it works in a bag, and reach its SSH from anywhere through a Tor onion service with no account.

**Architecture:** Screen off is a small core module (`src/backlight.c`: sysfs I/O plus a pure state machine) wired into the platform layer, the main loop and one Presets item. Tor is a new core module (`src/tor.c`) modelled on `src/sshd.c`: pure helpers (torrc, log parsing, onion validation, key staging, restart decisions) that are unit-tested on the desktop, plus process management that runs only on the device. `sshd_stop()` stops Tor, the `--ssh-watch` process supervises it after exit, and a connect screen with a QR code (vendored Nayuki qrcodegen) shows how to connect.

**Tech Stack:** C11, the existing `tests/t.h` harness (`make test`), SDL2 desktop build, Alpine 3.22 armv7 Docker build (`make dist`), Tor from Alpine, Nayuki QR Code generator (C, MIT).

**Spec:** `docs/superpowers/specs/2026-12-09-tor-remote-and-screen-off-design.md` (read it before starting; this plan argues from it).

## Global Constraints

- C11, built with the Makefile's `CFLAGS` (`-Wall -Wextra`): no new warnings.
- No new dependencies besides `tor` (Alpine package, bundled via `device/bundle-tool.sh`) and qrcodegen (vendored in `third_party/qrcodegen/`).
- Backlight path: `/sys/devices/virtual/disp/disp/attr/lcdbl`. Fallback brightness when the saved value is 0 or unreadable: `255`.
- Config keys: `[display] screen_off_after` (minutes, default `0` = never); `[tor] start_with_app` (default `no`).
- CLI: `fieldkit --tor-start`, `fieldkit --tor-stop`.
- Tor is forwarded to `127.0.0.1:<[ssh] port>` (default 1337), and only that port.
- torrc must contain `SocksPort 0`, `HiddenServiceSingleHopMode 1` and `HiddenServiceNonAnonymousMode 1`.
- Runtime files live under the private stage root (`sshd_pick_stage_root()`, e.g. `/run/fieldkit`), in `tor/`; SD card files live in `App/FieldKit/tor/` (`onion/`, `authorized_clients/`, `README.txt`).
- Tor restart: at most one attempt per 60 s; give up after 5 consecutive failures.
- Never report Tor as "failed" while `tor` is running; the state is "connecting" with the reason and elapsed time.
- Wording style: plain and specific, like the existing messages (e.g. "Add your public key to FieldKit/ssh/authorized_keys first"). Docs use British "licence".
- Commits: conventional prefixes as in `git log` (`feat:`, `docs:`, `fix:`). **No `Co-Authored-By` or any AI attribution lines.**
- On-device steps run over SSH as `ssh -p 1337 root@192.168.4.231` (Jeff's A30). Reading state is fine. **Before any step that changes the device (writing `lcdbl`, copying files, starting `tor`), tell Jeff what it will do and that it restores what it changes, then run it.** Never edit spruceOS files.

## Review Focus

1. **Field Kit starts while `lcdbl` is already 0** (a previous run was SIGKILLed while the screen was off): the screen must come back on at startup (set `255`). Test: `bl_startup_restores_dark_screen` (Task 2).
2. **The waking press is a repeating button or Menu**: holding D-pad down while the screen is off wakes it but must not auto-repeat; holding Menu wakes it but must not exit. Tests: `so_wake_swallows_hold_and_release`, `so_wake_on_menu_does_not_exit` (Tasks 2, 3).
3. **Tor's `hostname` file is partial, has a trailing newline, uppercase, or garbage**: never display an unvalidated address. Test: `tor_onion_validation` (Task 6).
4. **Tor's log is missing, empty or mid-write** (Tor just started, or the file was truncated): the state is "starting, 0%", with no crash and no stale "ready". Test: `tor_parse_log_empty_and_partial` (Task 6).
5. **The SD card has only `hs_ed25519_secret_key`** (the user copied just the key from a backup): it's still used, so the address is kept and Tor regenerates the rest. Test: `tor_stage_secret_key_only` (Task 7).

---

## File Structure

| File | Responsibility |
|---|---|
| `src/backlight.c/.h` (new) | `lcdbl` read/write with a fallback, and the screen-off state machine (pure, testable) |
| `src/platform.h`, `src/platform_fb.c`, `src/platform_sdl.c` | `plat_backlight(int on)` / `plat_backlight_lit()` |
| `src/config.c/.h` | new keys |
| `src/main.c` | screen-off wiring; `--tor-start` / `--tor-stop`; start with app; Tor restart while open |
| `src/ui_presets.c/.h` | **Screen off** and **Remote (Tor)** items, the `UI_REMOTE` connect screen, help text |
| `src/tor.c/.h` (new) | paths, torrc, log parsing, onion validation, key staging, markers, restart policy, process control, `remote_start` / `remote_stop` |
| `src/qr.c/.h` (new) | draw a QR code onto an `fk_canvas` |
| `third_party/qrcodegen/` (new) | vendored `qrcodegen.c`, `qrcodegen.h`, `LICENSE` |
| `src/sshd.c/.h` | test seam for the stage root; `sshd_stop()` stops Tor; the watcher supervises Tor |
| `src/cli.c`, `src/logshell.c` | `--status` Tor lines; "via Tor" client label |
| `device/Dockerfile`, `device/build.sh`, `device/check-dist.sh`, `device/notices.sh`, `Makefile` | bundle tor; compile qrcodegen |
| `tests/test_backlight.c`, `tests/test_tor.c`, `tests/test_qr.c` (new); `tests/test_ui_presets.c`, `tests/test_config.c`, `tests/test_cli.c` | tests |
| `docs/REMOTE.md` (new), `docs/SSH.md`, `docs/USAGE.md`, `docs/TESTING-ON-DEVICE.md`, `README.md`, `CHANGELOG.md`, `sdcard/FieldKit/fieldkit.conf`, `sdcard/FieldKit/tor/README.txt` (new) | docs |

---

## Part A: Screen off

### Task 1: Confirm the backlight control on the A30

**Files:** none (device check only).

- [ ] **Step 1: Tell Jeff** that the next command blanks the A30's screen for 3 seconds and then restores the previous brightness.
- [ ] **Step 2: Run the check**

```sh
ssh -p 1337 root@192.168.4.231 "nohup sh -c 'F=/sys/devices/virtual/disp/disp/attr/lcdbl; B=\$(cat \$F); echo 0 > \$F; sleep 3; echo \$B > \$F' >/dev/null 2>&1 & sleep 1; cat /sys/devices/virtual/disp/disp/attr/lcdbl; sleep 4; cat /sys/devices/virtual/disp/disp/attr/lcdbl"
```

Expected: `0`, then the original value (e.g. `255`).

- [ ] **Step 3: Ask Jeff whether the screen went fully dark** (not just dim). Write the answer into this task as a note. If it only dimmed, Task 3 Step 6 (the `FBIOBLANK` fallback) is required; otherwise skip that step.

### Task 2: Backlight I/O and the screen-off state machine

**Files:**
- Create: `src/backlight.h`, `src/backlight.c`, `tests/test_backlight.c`
- Modify: `src/config.h` (add `int screen_off_after;` to `fk_config`), `src/config.c` (parse `[display] screen_off_after`, a non-negative int; default 0), `tests/test_config.c`

**Interfaces:**
- Produces:
  - `#define FK_LCDBL_PATH "/sys/devices/virtual/disp/disp/attr/lcdbl"`, `#define FK_BL_DEFAULT 255`
  - `int bl_read(const char *path);` returns 0..255, or -1 if unreadable
  - `int bl_write(const char *path, int value);` returns 0 on success
  - `int bl_off(const char *path, int *saved);` saves the current value (or `FK_BL_DEFAULT` if it's ≤0 or unreadable), then writes 0
  - `int bl_on(const char *path, int saved);` writes `saved > 0 ? saved : FK_BL_DEFAULT`
  - `int bl_startup_fix(const char *path);` writes `FK_BL_DEFAULT` if the value reads 0; returns 1 if it did
  - `typedef struct { int off; int swallow; fk_button swallow_btn; long last_ms; } screen_off;`
  - `void so_init(screen_off *s, long now_ms);`
  - `void so_set_off(screen_off *s, int off, long now_ms);`
  - `int so_input(screen_off *s, fk_button btn, int pressed, int lit, long now_ms);` returns `SO_PASS` (handle normally), `SO_WAKE` (turn the screen on; consume) or `SO_EAT` (consume). `lit` is the real backlight state: if `s->off` but `lit`, clear `off` and return `SO_PASS`. A press while off returns `SO_WAKE` and records `swallow_btn`; that button's release returns `SO_EAT` and clears `swallow`; any other input while `swallow` is set passes. Every passed input updates `last_ms`.
  - `int so_idle_due(const screen_off *s, long now_ms, int after_min);` 1 if `!off && after_min > 0 && now_ms - last_ms >= after_min*60000`

- [ ] **Step 1: Write the failing tests** in `tests/test_backlight.c` (use a temp file as the "sysfs" path):
  - `bl_off_on_round_trip`: file holds `"180\n"` → `bl_off` gives saved 180 and the file reads 0 → `bl_on(path,180)` → the file reads 180.
  - `bl_off_saves_default_when_zero_or_missing`: file `"0"` → saved 255; missing file → `bl_off` returns -1 and saved 255.
  - `bl_startup_restores_dark_screen`: file `"0"` → `bl_startup_fix` returns 1 and the file reads 255; file `"120"` → returns 0 and the file is unchanged.
  - `so_wake_swallows_hold_and_release`: off; press DOWN → `SO_WAKE`; release DOWN → `SO_EAT`; press DOWN again → `SO_PASS`.
  - `so_wake_on_menu_does_not_exit`: off; press MENU → `SO_WAKE`; release MENU → `SO_EAT` (main.c never sees MENU, so the hold-to-exit timer never starts).
  - `so_lit_out_of_band_passes`: off; `so_input(..., lit=1, ...)` with press A → `SO_PASS` and `s.off == 0`.
  - `so_idle_due_timing`: `so_init(&s,0)`; `so_idle_due(&s, 119999, 2) == 0`; `so_idle_due(&s, 120000, 2) == 1`; `after_min=0` → 0; a passed input at t=100000 resets the timer.
  - In `tests/test_config.c`: `config_screen_off_after` checks that `[display]\nscreen_off_after = 5` → 5, the default is 0, and `-1` is rejected (same handling as other bad values).
- [ ] **Step 2: Run** `make test T=bl_` and `make test T=so_`. Expected: fails to build (`backlight.h` missing).
- [ ] **Step 3: Implement** `src/backlight.c` and the config key. `bl_write` opens with `O_WRONLY | O_TRUNC`, writes `"%d\n"` and checks the write.
- [ ] **Step 4: Run** `make test`. Expected: all pass.
- [ ] **Step 5: Commit** `feat: backlight control and screen-off state`

### Task 3: Screen off in the app

**Files:**
- Modify: `src/platform.h`, `src/platform_fb.c`, `src/platform_sdl.c`, `src/main.c`, `src/ui_presets.c`, `src/ui_presets.h`, `tests/test_ui_presets.c`, `sdcard/FieldKit/fieldkit.conf`, `docs/USAGE.md`

**Interfaces:**
- Consumes: Task 2's `bl_*` and `so_*`.
- Produces:
  - `void plat_backlight(int on);` and `int plat_backlight_lit(void);` (1 if lit)
  - `int uip_take_screen_off(ui_presets *u);` returns 1 once after the Screen off item is chosen, then 0

- [ ] **Step 1: Write the failing tests** in `tests/test_ui_presets.c`:
  - `ui_screen_off_item`: find the list index whose label is `"Screen off"`. Before the item is chosen, `uip_take_screen_off(u) == 0`. Choose it (move `sel` with DOWN, press A), then `uip_take_screen_off(u) == 1`, then 0 again, and `uip_screen(u) == UI_LIST`.
  - The existing test that walks every system item (around line 299) still passes with the new item.
- [ ] **Step 2: Run** `make test T=ui_screen_off`. Expected: FAIL.
- [ ] **Step 3: Implement the Presets item.** Add `SYS_SCREEN_OFF` to the enum right after `SYS_SSH_KEEP`, with label `"Screen off"` and description `"Turns the screen off. Field Kit, SSH and anything running keep going. Any button turns it back on."`. Add a Help & controls line: `"  Screen off (Presets)  any button wakes it; that press does nothing else"`.
- [ ] **Step 4: Implement the platform calls.**
  - `platform_fb.c`: `plat_init` calls `bl_startup_fix(FK_LCDBL_PATH)`. `plat_backlight(0)` calls `bl_off` and keeps the saved value in a static. `plat_backlight(1)` calls `bl_on`. `plat_backlight_lit()` returns `bl_read(...) != 0`. `plat_shutdown()` calls `plat_backlight(1)` if it's off.
  - `platform_sdl.c`: keep a static `dark` flag. `plat_present` shows a black frame while dark. `plat_backlight_lit()` returns `!dark`.
- [ ] **Step 5: Wire up `main.c`.** Add `screen_off so;` to `app`, with `so_init` after `plat_init`.
  - **In `handle_input`, before the Menu handling:** for `FK_IN_BUTTON`, call `so_input(&a->so, in->btn, in->pressed, plat_backlight_lit(), now)`. On `SO_WAKE`: `plat_backlight(1)`, `a->held = 0`, `a->dirty = 1`, return. On `SO_EAT`: return.
  - **In the loop:**
    - If `uip_take_screen_off(a->ui)` or `so_idle_due(&a->so, now, a->cfg.screen_off_after)`, call `so_set_off(&a->so, 1, now)` and `plat_backlight(0)`.
    - Skip `render()` while `a->so.off`, but keep pumping.
    - Add the idle deadline to the timeout calculation, so the loop wakes on time.
  - The exit paths already reach `plat_shutdown()`, which restores the backlight.
- [ ] **Step 6 (only if Task 1 found that `lcdbl = 0` only dims):** in `platform_fb.c`, `plat_backlight` also calls `ioctl(fb_fd, FBIOBLANK, on ? FB_BLANK_UNBLANK : FB_BLANK_POWERDOWN)`. If neither turns it off on the device, write `1` instead of `0` and note the limitation in `docs/USAGE.md`.
- [ ] **Step 7: Config and docs.**
  - Add to `fieldkit.conf` under `[display]`: `# Turn the screen off after this many minutes without a button press (0 = never).` followed by `screen_off_after = 0`.
  - In `docs/USAGE.md`: add a settings-table row, and a "Screen off" paragraph under Controls with the wake rule.
- [ ] **Step 8: Run** `make test`, then `make desktop && ./build/fieldkit --presets --press down,...` (enough downs to reach Screen off, then `a`) `--screenshot /private/tmp/claude-501/so.bmp --after 3000`. Expected: tests pass, and the screenshot is all black.
- [ ] **Step 9: Commit** `feat: screen off from Presets, with idle timer`

### Task 4: Verify screen off on the A30

- [ ] **Step 1:** `make dist`. Tell Jeff it will copy the new `fieldkit` binary to the A30 and keep the old one as `fieldkit.bak`. Then:

```sh
scp -P 1337 dist/App/FieldKit/fieldkit root@192.168.4.231:/tmp/fieldkit.new
ssh -p 1337 root@192.168.4.231 'cd /mnt/SDCARD/App/FieldKit && cp fieldkit fieldkit.bak && cp /tmp/fieldkit.new fieldkit'
```

- [ ] **Step 2: Ask Jeff to check, on the device:**
  - Presets → Screen off goes dark.
  - Pressing D-pad down wakes it, with no cursor move.
  - Holding Menu while dark wakes it without exiting.
  - With `screen_off_after = 1`, it goes dark after a minute.
  - Holding Menu to exit leaves spruceOS lit.
  - While dark, `ssh -p 1337 root@192.168.4.231 'pkill -TERM -f "fieldkit --app-dir"'` returns to a lit spruceOS.
- [ ] **Step 3:** Record the results in `docs/TESTING-ON-DEVICE.md` as new checklist items. Commit `docs: screen-off device checks`.

---

## Part B: Remote access over Tor

### Task 5: Bundle Tor and smoke-test it on the A30

**Files:**
- Modify: `device/Dockerfile` (add `tor` to `apk add`), `device/build.sh` (add `tor` to the `bundle-tool.sh` loop at line 40), `device/check-dist.sh` (`tor) args="--version" ;;`)

- [ ] **Step 1:** Make the three edits.
- [ ] **Step 2: Run** `make dist && make check-dist`. Expected: `check-dist: all N wrappers OK`, with `tor` included; `THIRD_PARTY.txt` lists `tor` and its libraries.
- [ ] **Step 3: Tell Jeff** this step copies `bin/tor`, `libexec/tor` and any new `lib/` files to the A30, runs Tor for about 2 minutes from `/run/fieldkit-tortest` with a throwaway onion service, then stops it and deletes the folder. Then run, with a torrc containing exactly:

```
SocksPort 0
DataDirectory /run/fieldkit-tortest/data
HiddenServiceDir /run/fieldkit-tortest/hs
HiddenServicePort 1337 127.0.0.1:1337
HiddenServiceSingleHopMode 1
HiddenServiceNonAnonymousMode 1
Log notice file /run/fieldkit-tortest/tor.log
```

  Both directories must be created 0700. Start with `App/FieldKit/bin/tor -f <torrc> &`. After 120 s, capture:
  - `grep Bootstrapped tor.log | tail -1`
  - the RSS from `grep VmRSS /proc/<pid>/status`
  - `cat hs/hostname`

  Then `kill <pid>` and `rm -rf /run/fieldkit-tortest`.

  Expected: `Bootstrapped 100% (done)`, RSS under 100 MB, and a 56-character `.onion` hostname.
- [ ] **Step 4:** If Tor fails on kernel 3.4.39 (for example a missing syscall in `tor.log`), stop and report to Jeff before continuing. The rest of Part B depends on this.
- [ ] **Step 5: Commit** `feat: bundle tor` (record the RSS and bootstrap time in the commit body).

### Task 6: Tor helpers: paths, torrc, log parsing, onion validation, policy

**Files:**
- Create: `src/tor.h`, `src/tor.c`, `tests/test_tor.c`

**Interfaces:**
- Produces:
  - `typedef struct { char dir[300], data[320], hs[320], torrc[320], log[320], pid[320]; } tor_paths;`
  - `void tor_paths_for(const char *stage_root, tor_paths *p);` gives `<root>/tor`, `<root>/tor/data`, `<root>/tor/hs`, `<root>/tor/torrc`, `<root>/tor/tor.log`, `<root>/tor/tor.pid`
  - `int tor_write_torrc(const tor_paths *p, int port, char *err, size_t n);` writes these lines (0600), in order: `SocksPort 0`, `DataDirectory <data>`, `HiddenServiceDir <hs>`, `HiddenServicePort <port> 127.0.0.1:<port>`, `HiddenServiceSingleHopMode 1`, `HiddenServiceNonAnonymousMode 1`, `Log notice file <log>`, `PidFile <pid>`, `RunAsDaemon 1`
  - `typedef struct { int pct; char step[96]; int done; int clock_skew; } tor_progress;`
  - `void tor_parse_log(const char *text, tor_progress *out);` The last `Bootstrapped N% (tag): Summary` line wins: `pct = N`, `step = Summary`, and `done = (N == 100)`. `clock_skew` is set if any line contains `clock skew` or `Clock skew` (case-insensitive match on "clock skew"). `NULL` or empty text gives all zeros.
  - `int tor_onion_valid(const char *text, char *out, size_t n);` takes the first line, strips trailing whitespace, and accepts exactly 56 characters from `[a-z2-7]` followed by `.onion`. Returns 0 and copies to `out` if valid, otherwise -1.
  - `void tor_client_label(const char *ip, int tor_on, char *out, size_t n);` gives `"via Tor"` when `tor_on` and `ip` is `127.0.0.1` or `::1`, otherwise `ip`.
  - `int tor_restart_due(long now_s, long *last_try_s, int *fails);` returns 1 when a restart should be attempted now (`now_s - *last_try_s >= 60` and `*fails < 5`), and updates `*last_try_s`; -1 once `*fails` reaches 5; otherwise 0. The caller increments `*fails` when a restart doesn't produce a running Tor, and resets it to 0 once Tor reaches `done`.

- [ ] **Step 1: Write the failing tests:**
  - `tor_paths_layout`: `tor_paths_for("/run/fieldkit", &p)`, then `T_EQ_STR(p.hs, "/run/fieldkit/tor/hs")` and the same for every field.
  - `tor_torrc_contents`: write to a temp dir with port 1337, then `T_CONTAINS` each of `"SocksPort 0\n"`, `"HiddenServicePort 1337 127.0.0.1:1337\n"`, `"HiddenServiceSingleHopMode 1\n"`, `"HiddenServiceNonAnonymousMode 1\n"`. Assert the file mode is 0600 and there's no `"SocksPort 9050"`.
  - `tor_parse_log_progress`: two Bootstrapped lines (`45% (requesting_descriptors): Asking for relay descriptors`, then `100% (done): Done`) give `pct == 100`, `done == 1`, `step == "Done"`.
  - `tor_parse_log_empty_and_partial`: `NULL` gives pct 0 and done 0. `"Dec 09 ... [notice] Bootstrapped 5"` (cut off mid-line) gives pct 0 and no crash.
  - `tor_parse_log_clock_skew`: a line with `"Received NETINFO cell with skewed time ... clock skew"` sets `clock_skew == 1`.
  - `tor_onion_validation`: a valid 56-character address plus `"\n"` is accepted, without the newline. 55 characters, uppercase, `"1"`/`"8"`/`"0"`, `.onion.evil`, and the empty string are all rejected.
  - `tor_client_label_cases`: `("127.0.0.1",1)` gives `"via Tor"`, `("127.0.0.1",0)` gives `"127.0.0.1"`, `("10.0.0.5",1)` gives `"10.0.0.5"`.
  - `tor_restart_policy`: `last = -1000, fails = 0`. At `now = 0` it returns 1. At `now = 30` it returns 0. At `now = 60` it returns 1. Set `fails = 5`: it returns -1.
- [ ] **Step 2: Run** `make test T=tor_`. Expected: fails to build.
- [ ] **Step 3: Implement** these functions in `src/tor.c`. Write the torrc with `O_CREAT|O_TRUNC|O_NOFOLLOW`, mode 0600.
- [ ] **Step 4: Run** `make test`. Expected: all pass.
- [ ] **Step 5: Commit** `feat: tor config, log parsing and onion validation`

### Task 7: Onion keys and client authorization staging

**Files:**
- Modify: `src/tor.h`, `src/tor.c`, `tests/test_tor.c`
- Create: `sdcard/FieldKit/tor/README.txt` (what `onion/` and `authorized_clients/` are; deleting `onion/` gives a new address; the secret key on the card lets anyone with the card impersonate the address)

**Interfaces:**
- Consumes: `sshd_private_dir()` from `sshd.h`.
- Produces:
  - `int tor_stage_onion(const char *app_dir, const char *hs_dir, char *err, size_t n);`
    - creates `hs_dir` (0700, via `sshd_private_dir`);
    - copies `app_dir/tor/onion/{hs_ed25519_secret_key,hs_ed25519_public_key,hostname}` (whichever exist) to `hs_dir` as 0600;
    - creates `hs_dir/authorized_clients` (0700) and copies in each regular `*.auth` file from `app_dir/tor/authorized_clients/` (0600);
    - refuses symlinks (same `O_NOFOLLOW` approach as `sshd_stage_keys`);
    - returns 0 even when the SD card has no keys.
  - `int tor_save_onion(const char *hs_dir, const char *app_dir);` If `app_dir/tor/onion/hs_ed25519_secret_key` is missing and `hs_dir`'s exists, it copies the three files to `app_dir/tor/onion/`, creating the folder. Returns 0 on success or if there's nothing to do.

- [ ] **Step 1: Write the failing tests:**
  - `tor_stage_copies_keys_and_auth`: put all three onion files plus `authorized_clients/laptop.auth` and `notes.txt` on the "card". After staging, all three files are in `hs` as 0600, `hs` is 0700, `hs/authorized_clients/laptop.auth` exists, and `notes.txt` was not copied.
  - `tor_stage_secret_key_only`: only `hs_ed25519_secret_key` on the card gives staging rc 0, and the key is staged.
  - `tor_stage_no_keys_ok`: nothing on the card gives rc 0, `hs` exists, and it's empty apart from `authorized_clients/`.
  - `tor_stage_refuses_symlinked_key`: if `onion/hs_ed25519_secret_key` is a symlink, rc != 0 and `err` mentions the file.
  - `tor_save_onion_copies_back_once`: `hs` has keys and the card has none, so the card gets them. Change the `hs` key and save again: the card copy is unchanged.
- [ ] **Step 2: Run** `make test T=tor_stage` and `make test T=tor_save`. Expected: FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `make test`. Expected: all pass.
- [ ] **Step 5: Commit** `feat: stage and persist onion keys`

### Task 8: Tor process control, remote start/stop, and SSH integration

**Files:**
- Modify: `src/tor.h`, `src/tor.c`, `src/sshd.h`, `src/sshd.c`, `tests/test_tor.c`, `tests/test_ssh.c`

**Interfaces:**
- Consumes: Tasks 6 and 7; `sshd_start`, `sshd_running`, `fk_state_path`, `read_private_file`, `kill_cmdline_matching`; `timesrc_kind`, `timesrc_ntp_start`, `timesrc_ntp_running`.
- Produces:
  - In `sshd.h`: `void sshd_stage_root_for_test(const char *dir);` When set, `sshd_pick_stage_root()` returns `dir` (no chain check). `NULL` restores normal behaviour.
  - In `sshd.h`: `int sshd_stop_calls_for_test(void);` returns how many times `sshd_stop()` has run in this process.
  - Marker names: `#define TOR_MARK_WANTED "tor-wanted"`, `#define TOR_MARK_STARTED_SSH "tor-started-ssh"`, `#define TOR_NOTE "tor-note"`
  - `void tor_mark(const char *name, int on);` and `int tor_marked(const char *name);` create or delete an empty private file via `fk_state_path`
  - `void tor_set_note(const char *text);` (a `NULL` text deletes it) and `int tor_note(char *out, size_t n);` (0 if a note exists)
  - `int tor_pid_is_tor(pid_t pid);` checks that `/proc/<pid>/cmdline` contains `libexec/tor` or ends in `/tor`
  - `int tor_running(void);`
  - `int tor_start(const fk_config *cfg, char *err, size_t n);`
    - on the desktop, refuses with "Tor runs on the device only";
    - otherwise: `tor_paths_for`, private dirs, `tor_stage_onion`, `tor_write_torrc`, then truncates the log and runs `bin/tor -f <torrc>`, which daemonises;
    - then waits up to 2 s for the pid file.
  - `void tor_stop(void);` sends SIGTERM to the pid from the pid file (after `tor_pid_is_tor`), then calls `tor_save_onion`.
  - `typedef struct { int running, ready, pct, clock_skew; char onion[64]; char step[96]; long started_s; char note[200]; } tor_state;`
  - `void tor_state_read(const fk_config *cfg, tor_state *st);` reads the pid, log, `hs/hostname` (via `tor_onion_valid`) and note. `ready = running && done && onion[0]`. When `ready` is first seen, it calls `tor_save_onion`.
  - `const tor_state *tor_state_cached(const fk_config *cfg);` refreshes at most every 2 s
  - `int remote_start(const fk_config *cfg, char *err, size_t n);`
    1. `tor_set_note(NULL)` and `tor_mark(TOR_MARK_WANTED,1)`.
    2. If `!sshd_running()`, `tor_mark(TOR_MARK_STARTED_SSH,1)`. Then call `sshd_start` either way: when SSH is already running, it only starts the watcher, which must run now that `WANTED` is set, even with `stop_after_idle = 0`. If it fails, unmark both and return its error.
    3. If the clock is `TS_UNSYNCED` and no NTP is running, start NTP.
    4. `tor_start`. On failure, `remote_stop()` and return its error.
  - `void remote_stop(void);` unmarks `WANTED`, calls `tor_stop()`, then, if `TOR_MARK_STARTED_SSH` is marked, unmarks it and calls `sshd_stop()`.
  - `sshd_stop()` changes: first `tor_mark(TOR_MARK_WANTED,0)` and `tor_stop()`; at the end `tor_mark(TOR_MARK_STARTED_SSH,0)`.
  - `spawn_watch` runs when `cfg->ssh_stop_after_idle > 0 || tor_marked(TOR_MARK_WANTED)`.
  - `sshd_watch_main`:
    - loops while `sshd_running()`;
    - checks idle only if `stop_after_idle > 0`;
    - each pass, if `tor_marked(WANTED) && !tor_running()`, uses `tor_restart_due` to retry `tor_start`;
    - on -1, calls `tor_set_note("Tor stopped and couldn't be restarted after 5 tries. Choose Remote (Tor) to start it again.")` and unmarks `WANTED`.

- [ ] **Step 1: Write the failing tests**, using `sshd_stage_root_for_test(<tmpdir>)` and resetting it at the end of each test:
  - `tor_markers_round_trip`: `tor_mark` / `tor_marked` / unmark.
  - `remote_stop_leaves_users_ssh`: `TOR_MARK_WANTED` set, `STARTED_SSH` not set. After `remote_stop()`: `WANTED` is cleared, `STARTED_SSH` is still unset. On the desktop, `sshd_stop` is never reached, so there's nothing to assert about dropbear. Add a static call counter `sshd_stop_calls_for_test()` in `sshd.c`, and assert it didn't change.
  - `remote_stop_stops_ssh_it_started`: both marked. After `remote_stop()`, both are cleared and `sshd_stop_calls_for_test()` went up by 1.
  - `sshd_stop_clears_tor_markers`: both marked. After `sshd_stop()`, both are cleared.
  - `tor_note_round_trip`: set, read, then clear with `NULL`.
  - `tor_start_refused_on_desktop`: rc != 0 and `err == "Tor runs on the device only"`.
  - `tor_state_with_fake_files`: in the tmp stage root, write `tor/tor.log` with `100% (done): Done` and `tor/hs/hostname` with a valid address, but no pid file. Then `tor_state_read` gives `running == 0`, `ready == 0`, `pct == 100`, and `onion` filled in.
- [ ] **Step 2: Run** `make test T=tor_` and `make test T=remote_`. Expected: FAIL.
- [ ] **Step 3: Implement** the code in `tor.c` and `sshd.c` above. `sshd.c` includes `tor.h`; `tor.c` includes `sshd.h`.
- [ ] **Step 4: Run** `make test`. Expected: all pass, including the existing `ssh_*` tests.
- [ ] **Step 5: Commit** `feat: tor process control and remote start/stop`

### Task 9: QR code drawing

**Files:**
- Create: `third_party/qrcodegen/qrcodegen.c`, `third_party/qrcodegen/qrcodegen.h`, `third_party/qrcodegen/LICENSE`, `src/qr.h`, `src/qr.c`, `tests/test_qr.c`
- Modify: `Makefile` (compile `third_party/qrcodegen/qrcodegen.c` into the core and test objects, add `-Ithird_party/qrcodegen`), `device/build.sh` (add `third_party/qrcodegen/qrcodegen.c` and `-Ithird_party/qrcodegen` to the fieldkit compile at line 15), `device/notices.sh` (list "Nayuki QR Code generator (MIT)" and copy its LICENSE to `licenses/qrcodegen.txt`)

**Interfaces:**
- Produces: `int qr_draw(fk_canvas *c, int x, int y, int max_px, const char *text);` Encodes in byte mode with `qrcodegen_Ecc_MEDIUM` and `boostEcl` on, at the largest integer module scale where (size + 8) × scale ≤ `max_px`, i.e. with a 4-module quiet zone. Draws black (`0x000000`) modules on white (`0xFFFFFF`). Returns the side length drawn in pixels, or -1 if it won't fit or can't encode.

- [ ] **Step 1: Vendor qrcodegen.** Fetch `qrcodegen.c` and `qrcodegen.h` from github.com/nayuki/QR-Code-generator, path `c/`, at the latest release tag. Record the tag in a line at the top of `third_party/qrcodegen/LICENSE`, below the MIT text from the repo's README. Then read both files in full before committing them.
- [ ] **Step 2: Write the failing tests:**
  - `qr_onion_address_size`: a valid 62-character onion address, drawn with `max_px = 300`, returns a value > 0 that's a multiple of (33 + 8), since version 4 is 33 modules. Pixel (x, y) is white (quiet zone), and the top-left finder module at (x + 4·scale, y + 4·scale) is black.
  - `qr_too_small_refuses`: `max_px = 30` returns -1.
- [ ] **Step 3: Run** `make test T=qr_`. Expected: FAIL.
- [ ] **Step 4: Implement** `src/qr.c`.
- [ ] **Step 5: Run** `make test`, then `make dist`. Expected: pass, and the device build compiles.
- [ ] **Step 6: Commit** `feat: QR code drawing (vendored qrcodegen)`

### Task 10: Remote access in the UI, the CLI and the logs

**Files:**
- Modify: `src/ui_presets.h`, `src/ui_presets.c`, `src/main.c`, `src/cli.c`, `src/logshell.c`, `src/config.h`, `src/config.c`, `tests/test_ui_presets.c`, `tests/test_cli.c`, `tests/test_config.c`

**Interfaces:**
- Consumes: Task 8's `remote_start`, `remote_stop`, `tor_state_cached`, `tor_note`, `tor_marked`, `tor_restart_due`, `tor_start`, `tor_running`; Task 9's `qr_draw`; Task 6's `tor_client_label`.
- Produces:
  - `UI_REMOTE` added to `ui_screen`
  - `int tor_start_with_app;` in `fk_config`, parsed from `[tor] start_with_app`
  - `void uip_set_tor_state_for_test(ui_presets *u, const tor_state *st);`: when set, the UI uses this instead of `tor_state_cached`

- [ ] **Step 1: Write the failing tests:**
  - `ui_remote_labels`, driven by the test state:
    - not running gives `"Remote (Tor): off"`;
    - running at pct 45 gives `"Remote (Tor): connecting 45%"`;
    - ready gives `"Remote (Tor): on"`.
  - `ui_remote_item_opens_connect_screen`: with the test state set to running, choosing the item gives `uip_screen(u) == UI_REMOTE`, and B returns to `UI_LIST`.
  - `ui_remote_connect_screen_draws_address`: with a ready test state and a valid onion, `uip_draw` onto a canvas doesn't crash. Check `uip_list_label` for the address-independent parts. Then render with `./build/fieldkit` debug flags in Step 7 and check by eye.
  - `config_tor_start_with_app`: the default is 0, and `yes` gives 1.
  - `cli_status_mentions_tor` in `tests/test_cli.c`: with Tor not running, the `cli_status` output contains `"Remote (Tor): off"`.
- [ ] **Step 2: Run** `make test T=ui_remote`, `make test T=config_tor` and `make test T=cli_status`. Expected: FAIL.
- [ ] **Step 3: Presets item and connect screen** (`ui_presets.c`).
  - Add `SYS_REMOTE` right after `SYS_SSH_KEEP`, with the labels above. The final order is SSH, SSH after exit, Remote (Tor), Screen off, Sync clock, and so on. Add its entry to the description table too. The description says: `"Reach SSH from anywhere through Tor, no account needed. Relays can see this network's public IP (single-onion mode, for less lag)."`
  - **Choosing the item:**
    - when off: `remote_start`, then `UI_REMOTE` (on error, show the error in `UI_MESSAGE`);
    - when running: `UI_REMOTE`.
  - **`UI_REMOTE` screen:**
    - B goes back, X calls `remote_stop()` and shows the message `"Remote access stopped."`
    - the help line at the bottom reads `"X stop remote access   B back"`.
  - **Connect screen content:**
    - while not ready: `Connecting to Tor: <pct>% - <step>` and the elapsed minutes;
    - after 3 minutes without `done`: `Still trying after <N> min: Tor may be blocked on this network`;
    - if `clock_skew` or `TS_UNSYNCED`: `Clock not set: Tor needs the right time. Use Set clock or Sync clock first`;
    - if there's no Wi-Fi IP: `No network`;
    - if `tor_note` exists: show it.
    - when ready:
      - the onion address split into two 28-character lines;
      - `Port 1337` (from cfg);
      - `qr_draw` on the right half, with `max_px` 240;
      - below it: `ssh -o ProxyCommand='nc -X 5 -x 127.0.0.1:9050 %h %p' -p 1337 root@<addr>` (wrapped);
      - `Saved ssh config: see docs/REMOTE.md`.
  - **Help & controls:** one line on Remote (Tor).
- [ ] **Step 4: Status bar** (`main.c` `draw_status`): left of the SSH label, `TOR` in `FK_ACCENT` when ready, `FK_DIM` while connecting, and `FK_ERR` when not running but `tor_note` exists.
- [ ] **Step 5: `main.c` wiring.**
  - Parse `--tor-start` (`remote_start`, printing `"Remote access starting. fieldkit --status shows the address when ready."`) and `--tor-stop` (`remote_stop`), next to the `--ssh-*` handling.
  - Add both to `usage()`.
  - After `start_shell(a)`: if `a->cfg.is_device && a->cfg.tor_start_with_app && !tor_running()`, call `remote_start`. On error, `tor_set_note(err)`.
  - Once per second in the loop: if `tor_marked(TOR_MARK_WANTED) && !tor_running()`, run the same `tor_restart_due` / `tor_start` / note logic as the watcher. Factor it into `void tor_supervise_tick(const fk_config *cfg, long now_s);` in `tor.c`, and call it from both places. Replace the inline loop body in `sshd_watch_main` with it.
- [ ] **Step 6: CLI and logs.**
  - `cli_status`: after the SSH block, print `Remote (Tor): off` / `connecting N% (<step>)` / `on`. When ready, also print `  address: <onion>`, then `  connect with: ssh -o ProxyCommand='nc -X 5 -x 127.0.0.1:9050 %h %p' -p <port> root@<onion>`, and the note if there is one.
  - `cli_status` connected-IP list and `logshell.c` `client_ip()`: pass the address through `tor_client_label(ip, tor_running(), ...)`.
- [ ] **Step 7: Run** `make test`. Then use `make desktop` and the existing `--screenshot` / `--press` flags to capture the Presets list and the connect screen with a fake ready state. For that, add a debug-only `--fake-tor-ready ONION` flag that calls `uip_set_tor_state_for_test`, and list it in the `usage()` debug line. View the BMPs. Expected: tests pass; the address, port, QR code and ssh line are legible and nothing overlaps.
- [ ] **Step 8: Commit** `feat: remote access over Tor in Presets, status and CLI`

### Task 11: Docs and config

**Files:**
- Create: `docs/REMOTE.md`
- Modify: `docs/SSH.md` (link to REMOTE.md under a short "From anywhere" section), `docs/USAGE.md` (Presets items, status bar `TOR`, settings rows for `[tor] start_with_app`), `README.md` (feature bullet under Terminal, a quick-start line, a docs-table row, a Tor sentence under Responsible use, and acknowledgements for Tor and qrcodegen), `sdcard/FieldKit/fieldkit.conf` (a `[tor]` section: `# Start remote access over Tor (and SSH) whenever Field Kit opens.` then `start_with_app = no`), `CHANGELOG.md` (an Unreleased entry for both features), `docs/TESTING-ON-DEVICE.md` (the Tor checklist from the spec's Testing section)

`docs/REMOTE.md` sections, in this order:
- **What it is**: no account, Tor volunteers.
- **Turn it on**: the Presets item, `start_with_app`, `--tor-start`.
- **On your laptop**:
  - `brew install tor && brew services start tor`, or `sudo apt install tor`;
  - an `~/.ssh/config` block with `Host a30-tor`, `HostName <addr>.onion`, `Port 1337`, `User root`, `ProxyCommand nc -X 5 -x 127.0.0.1:9050 %h %p`.
- **On a phone**: Orbot plus an SSH app with SOCKS proxy 127.0.0.1:9050.
- **Only your laptop (client authorization)**: the manual x25519 key-pair recipe. The `.auth` file goes in `App/FieldKit/tor/authorized_clients/`, and the `.auth_private` file in the laptop's `ClientOnionAuthDir`. Test the recipe before documenting it.
- **What it costs**:
  - the single-onion trade-off: relays see this network's public IP, and the service is announced as non-anonymous;
  - the lag;
  - the clock requirement;
  - Tor may be blocked or noticed: check your rules of engagement.
- **When it stops**: it follows SSH, idle auto-off, and restarts with the give-up note.
- **The address**: `tor/onion/` on the card, deleting it gives a new address, and the card's secret key.

- [ ] **Step 1:** Write the docs.
- [ ] **Step 2:** Check every command in `REMOTE.md` against the code (flag names, ports and paths).
- [ ] **Step 3: Commit** `docs: remote access over Tor`

### Task 12: End-to-end on the A30

- [ ] **Step 1:** `make dist && make check-dist`.
- [ ] **Step 2: Tell Jeff** this copies the new build's `fieldkit`, `bin/tor`, `libexec/tor`, new `lib/` files and `tor/README.txt` to the A30. The old `fieldkit` is already backed up as `fieldkit.bak`. Then copy them.
- [ ] **Step 3: Ask Jeff** whether to install Tor on this Mac (`brew install tor`) for the laptop side, since it changes his machine. If he says no, he runs the laptop step himself.
- [ ] **Step 4: Run the device checks.**
  - `ssh -p 1337 root@192.168.4.231 '/mnt/SDCARD/App/FieldKit/fieldkit --tor-start'`, then poll `fieldkit --status` until it shows `on`.
  - From the Mac, with Tor running: `ssh -o ProxyCommand='nc -X 5 -x 127.0.0.1:9050 %h %p' -p 1337 root@<addr> 'echo ok'` prints `ok`.
  - The newest file in `logs/sessions/` says `via Tor`.
- [ ] **Step 5: Ask Jeff to check, on the device:**
  - the Presets label and connect screen, with a QR code his phone scans as the address;
  - X stops remote access, and SSH stops too if remote access started it;
  - after a reboot and starting it again, the address is the same.
- [ ] **Step 6:** Check the idle stop: with `stop_after_idle = 1`, Tor's pid is gone within about 1 minute of the last session closing.
- [ ] **Step 7:** Check the restart: `kill <tor pid>` over SSH, and within about 60 s `--status` shows `connecting` again.
- [ ] **Step 8:** Record RSS and the results in `docs/TESTING-ON-DEVICE.md`. Commit `docs: tor device checks`.
