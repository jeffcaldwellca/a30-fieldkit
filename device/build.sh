#!/bin/sh
# Runs inside the linux/arm/v7 Alpine container with the repo mounted at /src.
set -eu
cd /src
DIST=/src/dist/App
OUT=$DIST/FieldKit
rm -rf /src/dist
mkdir -p "$OUT/bin" "$OUT/lib" "$OUT/libexec" "$OUT/share" /tmp/fkb/vterm

echo "== fieldkit (static)"
for f in third_party/libvterm/src/*.c; do
    gcc -std=c99 -O2 -w -Ithird_party/libvterm/include -c "$f" -o "/tmp/fkb/vterm/$(basename "$f" .c).o"
done
SRC=$(ls src/*.c | grep -v platform_sdl.c)
gcc -std=c11 -O2 -Wall -Wextra -D_DEFAULT_SOURCE -Isrc -Ithird_party/libvterm/include -Ithird_party/qrcodegen -static \
    -o "$OUT/fieldkit" $SRC third_party/qrcodegen/qrcodegen.c /tmp/fkb/vterm/*.o -lutil
strip "$OUT/fieldkit"

echo "== busybox + applet wrappers"
cp /bin/busybox.static "$OUT/bin/busybox"
APPLETS="sh ash ip ping traceroute nslookup ntpd hwclock less vi top ps netstat wget nc \
  grep egrep sed awk find xargs head tail sort uniq cut tr wc ls cat cp mv rm mkdir rmdir ln \
  chmod touch date df du free uptime dmesg kill killall pidof ifconfig route arp tar gzip gunzip \
  zcat md5sum sha256sum hexdump xxd od strings diff tee timeout watch nohup env which clear \
  reset stty base64 seq sleep printf test expr basename dirname realpath tftp telnet whois \
  ping6 arping iplink ipaddr iproute"
AVAILABLE=" $(/bin/busybox.static --list | tr '\n' ' ') "
for a in $APPLETS; do
    case "$AVAILABLE" in *" $a "*) ;; *) continue ;; esac
    cat > "$OUT/bin/$a" <<WRAP
#!/bin/sh
exec "\${0%/*}/busybox" $a "\$@"
WRAP
    chmod +x "$OUT/bin/$a"
done

echo "== bundled tools"
export FK_BUNDLED_LIST=/tmp/fkb/bundled
echo /bin/busybox.static > "$FK_BUNDLED_LIST"
for t in nmap dropbear dropbearkey dbclient scp curl tmux nano rsync /usr/lib/ssh/sftp-server \
         tcpdump socat mke2fs tor; do
    sh device/bundle-tool.sh "$t" "$OUT"
done
# curl finds the bundled CA certificates even outside Field Kit's shell profile.
sed -i 's#^exec #export CURL_CA_BUNDLE="${CURL_CA_BUNDLE:-$D/share/ca-certificates.crt}"\nexec #' "$OUT/bin/curl"
# OpenSSH-style name for dropbear's client (git and habit both expect "ssh").
printf '#!/bin/sh\nexec "${0%%/*}/dbclient" "$@"\n' > "$OUT/bin/ssh"; chmod +x "$OUT/bin/ssh"
sh device/bundle-direct.sh "$OUT"

echo "== Alpine base system pin (downloaded on the device by bin/alpine)"
AV=$(. /etc/os-release && echo "$VERSION_ID" | cut -d. -f1,2)
REL=https://dl-cdn.alpinelinux.org/alpine/v$AV/releases/armv7
YAML=$(wget -qO- "$REL/latest-releases.yaml")
FILE=$(echo "$YAML" | awk '/flavor: alpine-minirootfs/{f=1} f && /file:/{print $2; exit}')
SUM=$(echo "$YAML" | awk '/flavor: alpine-minirootfs/{f=1} f && /sha256:/{print $2; exit}')
[ -n "$FILE" ] && [ -n "$SUM" ] || { echo "could not read $REL/latest-releases.yaml"; exit 1; }
printf 'branch=v%s\nurl=%s/%s\nsha256=%s\n' "$AV" "$REL" "$FILE" "$SUM" > "$OUT/share/alpine-rootfs.txt"
cat "$OUT/share/alpine-rootfs.txt"
cp -R /usr/share/nmap "$OUT/share/nmap"
echo /usr/share/nmap/nmap-services >> "$FK_BUNDLED_LIST"
echo /usr/share/nmap/nselib/afp.lua >> "$FK_BUNDLED_LIST"
echo /usr/share/nmap/scripts/http-title.nse >> "$FK_BUNDLED_LIST"
cp /etc/ssl/certs/ca-certificates.crt "$OUT/share/ca-certificates.crt"
echo /etc/ssl/certs/ca-certificates.crt >> "$FK_BUNDLED_LIST"
mkdir -p "$OUT/share/terminfo"
for ti in x/xterm x/xterm-256color s/screen s/screen-256color t/tmux t/tmux-256color l/linux v/vt100; do
    for base in /etc/terminfo /usr/share/terminfo; do
        if [ -f "$base/$ti" ]; then mkdir -p "$OUT/share/terminfo/$(dirname $ti)"; cp -L "$base/$ti" "$OUT/share/terminfo/$ti"; echo "$base/$ti" >> "$FK_BUNDLED_LIST"; break; fi
    done
done

echo "== app files"
cp -R sdcard/FieldKit/. "$OUT/"
rm -rf "$OUT/logs" "$OUT/state" "$OUT/home"
mkdir -p "$OUT/logs/sessions" "$OUT/state" "$OUT/home"
cp -R sdcard/FieldKitProbe "$DIST/FieldKitProbe"
chmod +x "$OUT/launch.sh" "$DIST/FieldKitProbe/launch.sh"

echo "== licences"
sh device/notices.sh "$FK_BUNDLED_LIST" "$OUT"

echo "== done"
du -sh "$OUT"
