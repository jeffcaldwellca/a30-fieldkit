#!/bin/sh
# Bundles python3 and git so they run directly, without the loader wrapper: their
# ELF files get the bundled musl loader as an absolute interpreter (the app always
# lives at /mnt/SDCARD/App/FieldKit on spruceOS) and an $ORIGIN-relative library
# path. They need this because they re-execute themselves or their helpers
# (sys.executable, git-remote-https), which a wrapper can't intercept.
# Usage: bundle-direct.sh <app dir>   (FK_BUNDLED_LIST collects source paths)
set -eu
OUT="$1"
FKROOT=/mnt/SDCARD/App/FieldKit
LOADER="$FKROOT/lib/ld-musl-armhf.so.1"
LIST="${FK_BUNDLED_LIST:-/dev/null}"

# copy_libs FILE: every shared library FILE needs, into $OUT/lib.
copy_libs() {
    ldd "$1" 2>/dev/null | while read -r left arrow path rest; do
        if [ "$arrow" = "=>" ] && [ -f "$path" ]; then
            [ -f "$OUT/lib/$left" ] || cp -L "$path" "$OUT/lib/$left"
            echo "$path" >> "$LIST"
        fi
    done
}
# direct_exe SRC DEST RPATH: copy an executable and make it run straight from the card.
direct_exe() {
    cp -L "$1" "$2"
    echo "$1" >> "$LIST"
    copy_libs "$1"
    patchelf --set-interpreter "$LOADER" --set-rpath "$3" "$2"
    chmod +x "$2"
}
is_elf() { [ "$(head -c 4 "$1" | od -An -c | tr -d ' ')" = "177ELF" ]; }

echo "-- python3"
PYV=$(python3 -c 'import sys; print("%d.%d" % sys.version_info[:2])')
direct_exe "$(readlink -f /usr/bin/python3)" "$OUT/libexec/python$PYV" '$ORIGIN/../lib'
copy_libs "/usr/lib/libpython$PYV.so.1.0"
cp -L "/usr/lib/libpython$PYV.so.1.0" "$OUT/lib/"
echo "/usr/lib/libpython$PYV.so.1.0" >> "$LIST"
mkdir -p "$OUT/lib/python$PYV"
# The standard library, minus what only matters on a build machine.
(cd "/usr/lib/python$PYV" && tar -cf - --exclude='./config-*' --exclude='./site-packages/*' .) \
    | (cd "$OUT/lib/python$PYV" && tar -xf -)
echo "/usr/lib/python$PYV/os.py" >> "$LIST"
# Alpine marks its Python as apk-managed; on the card, pip installs are the user's call.
rm -f "$OUT/lib/python$PYV/EXTERNALLY-MANAGED"
for so in "$OUT/lib/python$PYV/lib-dynload/"*.so; do
    copy_libs "/usr/lib/python$PYV/lib-dynload/${so##*/}"
done
cat > "$OUT/bin/python3" <<WRAP
#!/bin/sh
D="\$(cd "\${0%/*}/.." && pwd)"
export PYTHONHOME="\$D" SSL_CERT_FILE="\${SSL_CERT_FILE:-\$D/share/ca-certificates.crt}"
exec "\$D/libexec/python$PYV" "\$@"
WRAP
cp "$OUT/bin/python3" "$OUT/bin/python"
chmod +x "$OUT/bin/python3" "$OUT/bin/python"

echo "-- git"
G="$OUT/libexec/git-core"
mkdir -p "$G" "$OUT/share/git-core"
direct_exe /usr/bin/git "$G/git" '$ORIGIN/../../lib'
for f in /usr/libexec/git-core/*; do
    name=${f##*/}
    if [ -L "$f" ]; then
        target=$(readlink -f "$f")
        # Builtins are links to git itself and run in-process: skip them.
        [ "$target" = /usr/bin/git ] && continue
        # Other links (git-remote-https -> git-remote-http) become tiny scripts.
        printf '#!/bin/sh\nexec "${0%%/*}/%s" "$@"\n' "${target##*/}" > "$G/$name"
        chmod +x "$G/$name"
    elif [ -d "$f" ]; then
        cp -R "$f" "$G/$name"
    elif is_elf "$f"; then
        direct_exe "$f" "$G/$name" '$ORIGIN/../../lib'
    else
        cp "$f" "$G/$name"
    fi
done
cp -R /usr/share/git-core/templates "$OUT/share/git-core/templates"
cat > "$OUT/bin/git" <<'WRAP'
#!/bin/sh
D="$(cd "${0%/*}/.." && pwd)"
export GIT_EXEC_PATH="$D/libexec/git-core" GIT_TEMPLATE_DIR="$D/share/git-core/templates"
export GIT_SSL_CAINFO="${GIT_SSL_CAINFO:-$D/share/ca-certificates.crt}"
exec "$D/libexec/git-core/git" "$@"
WRAP
chmod +x "$OUT/bin/git"
# Server side of git over SSH, so repositories on the device can be cloned remotely.
for c in upload-pack receive-pack upload-archive; do
    printf '#!/bin/sh\nexec "${0%%/*}/git" %s "$@"\n' "$c" > "$OUT/bin/git-$c"
    chmod +x "$OUT/bin/git-$c"
done
