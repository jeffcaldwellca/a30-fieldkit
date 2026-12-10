#!/bin/sh
# Writes THIRD_PARTY.txt for the device build: every Alpine package whose files
# were copied into the app folder, with its version, licence and source location,
# plus the licence texts of the code compiled into fieldkit itself.
# Usage: notices.sh <list of bundled file paths> <output dir>
set -eu
LIST="$1"; OUT="$2"
DB=/lib/apk/db/installed

PKGS=$(sort -u "$LIST" | while read -r f; do
    apk info --who-owns "$f" 2>/dev/null | sed -n 's/.* is owned by //p'
done | sort -u)

{
cat <<'HEAD'
Third-party software in Field Kit
=================================

fieldkit itself is MIT-licensed (see LICENSE). It is statically linked with:
  - libvterm 0.3.3 (MIT), with the memory-safety fixes marked "FieldKit patch"
  - Nayuki QR Code generator (MIT)
  - musl libc (MIT)
and embeds glyphs from the Spleen 8x16 font (BSD-2-Clause). The fieldkit,
libvterm, QR Code generator and Spleen licence texts are in licenses/; musl's is at
https://git.musl-libc.org/cgit/musl/tree/COPYRIGHT

The programs in bin/, libexec/ and lib/ are unmodified binaries from the Alpine
Linux 3.22 armv7 packages below. Each package's source, build recipe and patches
are at:
  https://gitlab.alpinelinux.org/alpine/aports/-/tree/3.22-stable/<repo>/<origin>
where <origin> is listed for each package. GPL and NPSL sources for these exact
versions are also attached to each Field Kit release on GitHub
(fieldkit-<version>-sources.tar.gz).

package (origin)                         version                licence
HEAD
for pv in $PKGS; do
    awk -v want="$pv" '
        /^P:/ { p = substr($0, 3) } /^V:/ { v = substr($0, 3) }
        /^L:/ { l = substr($0, 3) } /^o:/ { o = substr($0, 3) }
        /^$/  { if (p "-" v == want) printf "%-40s %-22s %s\n", p " (" o ")", v, l; p = v = l = o = "" }
    ' "$DB"
done
cat <<'TAIL'

nmap's "custom" licence is the Nmap Public Source License (https://nmap.org/npsl/).
libgcc and libstdc++ are covered by the GCC Runtime Library Exception; their
source is in the gcc aport above and at https://gcc.gnu.org/.
TAIL
} > "$OUT/THIRD_PARTY.txt"

mkdir -p "$OUT/licenses"
cp /src/LICENSE "$OUT/licenses/fieldkit.txt"
cp /src/third_party/libvterm/LICENSE "$OUT/licenses/libvterm.txt"
cp /src/third_party/qrcodegen/LICENSE "$OUT/licenses/qrcodegen.txt"
cp /src/third_party/spleen/LICENSE "$OUT/licenses/spleen.txt"
# Package list for tools/fetch-sources.sh (kept outside the app folder).
echo "$PKGS" > /src/dist/packages.txt
