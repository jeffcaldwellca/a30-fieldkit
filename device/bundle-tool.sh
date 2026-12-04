#!/bin/sh
# Copies an Alpine binary plus its shared libraries into the app folder and writes a
# wrapper that runs it through the bundled musl loader, so nothing depends on the
# device's own libc. FAT can't hold symlinks, so everything is copied as real files.
set -eu
TOOL="$1"; OUT="$2"
BIN=$(command -v "$TOOL")
NAME=$(basename "$BIN")
cp -L "$BIN" "$OUT/libexec/$NAME"
ldd "$BIN" 2>/dev/null | while read -r left arrow path rest; do
    if [ "$arrow" = "=>" ] && [ -f "$path" ]; then
        [ -f "$OUT/lib/$left" ] || cp -L "$path" "$OUT/lib/$left"
    fi
done
[ -f "$OUT/lib/ld-musl-armhf.so.1" ] || cp -L /lib/ld-musl-armhf.so.1 "$OUT/lib/ld-musl-armhf.so.1"
cat > "$OUT/bin/$NAME" <<WRAP
#!/bin/sh
# Locate the app folder from this script's own path, not \$FK_HOME. Shell built-ins
# only: bin/ also holds a "dirname" wrapper, which would end up calling itself.
D="\$(cd "\${0%/*}/.." && pwd)"
exec "\$D/lib/ld-musl-armhf.so.1" --library-path "\$D/lib" "\$D/libexec/$NAME" "\$@"
WRAP
chmod +x "$OUT/bin/$NAME" "$OUT/libexec/$NAME"
