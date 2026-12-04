# Publishing and releasing

## GitHub repository settings

- **Name:** `a30-fieldkit`
- **Description:** Pocket terminal and network checker for the Miyoo A30
  (spruceOS): on-screen-keyboard shell, key-only SSH, scoped one-button nmap
  checks, everything logged. For authorised security testing.
- **Topics:** `miyoo-a30` `spruceos` `handheld` `pentesting` `security-tools`
  `network-scanner` `nmap` `terminal-emulator` `libvterm` `ssh` `embedded-linux`
  `armv7` `c`
- **Features:** Issues on; Discussions optional; Wiki off.
- **Security:** turn on *Private vulnerability reporting* (Settings → Code
  security), which `SECURITY.md` points to.
- **Social preview:** `docs/images/presets.png` works (Settings → General).

With the GitHub CLI, from the repo root (creates the public repo and pushes `main`):

```sh
gh repo create a30-fieldkit --public --source . --push \
  --description "Pocket terminal and network checker for the Miyoo A30 (spruceOS): on-screen-keyboard shell, key-only SSH, scoped one-button nmap checks, everything logged. For authorised security testing."
gh repo edit --enable-wiki=false \
  --add-topic miyoo-a30,spruceos,handheld,pentesting,security-tools,network-scanner,nmap,terminal-emulator,libvterm,ssh,embedded-linux,armv7,c
```

## Cutting a release

1. Set the version in `src/fk.h` (`FK_VERSION`), move the Unreleased notes in
   `CHANGELOG.md` under a new `## [x.y.z] - YYYY-MM-DD` heading, and add the
   compare link at the bottom. Commit.
2. Check locally:
   ```sh
   make test asan
   make dist check-dist sources release   # dist/fieldkit-x.y.z-*.zip, SHA256SUMS
   ```
3. Tag and push:
   ```sh
   git tag -a vx.y.z -m "Field Kit vx.y.z"
   git push origin main vx.y.z
   ```
4. The **Release** workflow rebuilds everything, attaches
   `fieldkit-x.y.z-miyoo-a30.zip`, `fieldkit-x.y.z-sources.tar.gz` and
   `SHA256SUMS`, and opens a **draft** release with the changelog section as its
   notes (0.x versions are marked pre-release). Check it, then publish.

To release by hand instead: `gh release create vx.y.z --draft --prerelease
--title "Field Kit vx.y.z" --notes-file <notes> dist/fieldkit-x.y.z-* dist/SHA256SUMS`.

## Why the sources archive

The device package bundles unmodified Alpine binaries, some under the GPL, LGPL
or the Nmap Public Source License. Those licences require the corresponding
source to accompany the binaries, so every release attaches
`fieldkit-x.y.z-sources.tar.gz` (Alpine build recipes and patches plus the
upstream archives, from `make sources`). Don't publish a release without it.
`App/FieldKit/THIRD_PARTY.txt` lists every bundled package with its version and
licence.
