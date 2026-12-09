# Contributing

Thanks for helping. Field Kit is tested on a Miyoo A30 running spruceOS, so the
most useful reports come from **your own A30**, especially on other spruceOS
versions. Work through the [on-device checklist](docs/TESTING-ON-DEVICE.md) and
open an issue with what you find, including your spruceOS version and
`App/FieldKit/probe.log` if buttons or rotation are wrong.

## Changes

1. Open an issue first for anything larger than a small fix, so we can agree on
   the approach.
2. Write a failing test in `tests/` first, then the fix. `make test` must pass
   (macOS or Linux, with SDL2 installed; see [docs/BUILDING.md](docs/BUILDING.md)).
3. If you touch terminal parsing or `third_party/libvterm`, also run `make asan`
   and `make ubsan-arm`.
4. If you touch `device/` or the bundled tools, run `make dist check-dist check-extra`.
5. Add a line to `CHANGELOG.md` under Unreleased.

New presets are welcome if they stay inside the project's scope: checks against
networks and hosts the user is authorised to test, with a target type that keeps
the scope explicit. Over-the-air attacks are out of scope.

## Style

C11, no dependencies beyond libvterm, plus SDL2 for the desktop build. Keep files focused,
check every return value that can fail, and avoid unbounded loops or allocations
driven by input.
