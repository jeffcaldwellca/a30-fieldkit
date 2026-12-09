#!/bin/sh
# Functional checks for python3, git, tcpdump, socat, nano, ssh and the Alpine
# environment. Runs in a privileged glibc ARMv7 container (no musl on the system,
# like the A30) with the app folder at /mnt/SDCARD/App/FieldKit and network access.
set -u
FK=/mnt/SDCARD/App/FieldKit
export PATH="$FK/bin:$PATH" HOME=/tmp/fkhome TERM=dumb
mkdir -p "$HOME"
fail=0
ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; fail=1; }
check() { name=$1; shift; if out=$("$@" 2>&1); then ok "$name"; else bad "$name"; echo "$out" | tail -5 | sed 's/^/     /'; fi; }

# Nothing may find a musl library outside the app folder (the A30 has none).
[ ! -e /lib/ld-musl-armhf.so.1 ] || { echo "test image has musl; can't prove anything"; exit 1; }

check "python3 runs" python3 -c 'import sys; assert sys.version_info >= (3, 12)'
check "python3 C modules (ssl, sqlite3, ctypes, zlib, bz2, lzma, json, readline, hashlib)" \
    python3 -c 'import ssl, sqlite3, ctypes, zlib, bz2, lzma, json, readline, hashlib, decimal, socket, select'
check "python3 sys.executable runs" \
    python3 -c 'import subprocess, sys; assert subprocess.run([sys.executable, "-c", "print(42)"], capture_output=True, text=True).stdout == "42\n"'
check "python3 https certificate check" \
    python3 -c 'import ssl, urllib.request; urllib.request.urlopen("https://dl-cdn.alpinelinux.org/", timeout=20)'

R=/tmp/fkrepo; rm -rf "$R" /tmp/fkclone
check "git init/commit" sh -c "git init -q $R && cd $R && echo hi > f && git add f && \
    git -c user.name=t -c user.email=t@example.com commit -qm first && git log --oneline | grep -q first"
check "git local clone (upload-pack)" git clone -q "$R" /tmp/fkclone
check "git clone over https (remote helper)" sh -c 'git ls-remote https://github.com/git/git.git HEAD | grep -q HEAD'

check "tcpdump runs" tcpdump --version
# Live capture needs an ioctl the ARM emulator doesn't pass through, so decode a
# capture file instead (same libpcap and dissectors): one ICMP echo request.
python3 -c '
import struct
ip = bytes.fromhex("45000054000040004001f7a90a0000010a000002")
icmp = bytes.fromhex("0800f7ff00000000")
pkt = bytes(12) + b"\x08\x00" + ip + icmp + bytes(56)
hdr = struct.pack("<IHHiIII", 0xa1b2c3d4, 2, 4, 0, 0, 65535, 1)
open("/tmp/one.pcap", "wb").write(hdr + struct.pack("<IIII", 0, 0, len(pkt), len(pkt)) + pkt)
'
check "tcpdump decodes a capture" sh -c 'tcpdump -n -r /tmp/one.pcap 2>&1 | grep -q "10.0.0.1 > 10.0.0.2: ICMP echo request"'
check "socat relays" sh -c 'echo socat-ok | socat - SYSTEM:cat | grep -q socat-ok'
check "nano runs" nano --version
# A real edit through a terminal, pointed at the bundled terminfo (as on the A30):
# type a line, Ctrl-X, "y" to save, Enter to keep the name.
check "nano edits and saves a file" sh -c "rm -f /tmp/n.txt; \
    (sleep 2; printf 'nano-ok'; sleep 1; printf '\\030'; sleep 1; printf 'y'; sleep 1; printf '\\r'; sleep 2) | \
    TERM=xterm-256color TERMINFO=$FK/share/terminfo script -qec 'nano /tmp/n.txt' /dev/null >/dev/null 2>&1; \
    grep -qx nano-ok /tmp/n.txt"
check "mke2fs formats" sh -c 'dd if=/dev/zero of=/tmp/fs.img bs=1M count=8 2>/dev/null && mke2fs -q -F -t ext4 /tmp/fs.img'

# ssh (dbclient) against a local dropbear.
mkdir -p /root/.ssh /tmp/fkhost "$HOME/.ssh"
dropbearkey -t ed25519 -f /tmp/fkhost/hostkey >/dev/null 2>&1
dropbearkey -t ed25519 -f "$HOME/.ssh/id_dropbear" >/dev/null 2>&1
dropbearkey -y -f "$HOME/.ssh/id_dropbear" | grep '^ssh-' > /root/.ssh/authorized_keys && chmod 600 /root/.ssh/authorized_keys
env PATH=/usr/bin:/bin "$FK/bin/dropbear" -p 2299 -r /tmp/fkhost/hostkey -P /tmp/fkhost/pid -E 2>/tmp/fkhost/log
sleep 1
check "ssh (dbclient) key login" sh -c 'ssh -y -p 2299 -i $HOME/.ssh/id_dropbear root@127.0.0.1 echo ssh-ok </dev/null | grep -q ssh-ok'
kill "$(cat /tmp/fkhost/pid)" 2>/dev/null

# Alpine environment (needs loop devices: run the container with --privileged).
if [ -e /dev/loop-control ]; then
    export FK_ALPINE_DIR=/tmp/fkalpine FK_ALPINE_MNT=/tmp/fkalpine-mnt
    check "alpine setup" alpine setup 256
    check "alpine apk add" alpine apk add -q jq
    check "alpine runs installed software" sh -c 'echo "{\"a\":7}" | alpine jq .a | grep -qx 7'
    check "alpine sees the SD card" sh -c 'alpine ls /mnt/SDCARD/App/FieldKit/fieldkit.conf'
    check "alpine status" sh -c 'alpine status | grep -q "mounted at"'
    check "alpine umount" alpine umount
    check "alpine refuses a second setup" sh -c '! alpine setup 256 >/dev/null 2>&1'
    check "alpine remove" sh -c 'echo yes | alpine remove && [ ! -e /tmp/fkalpine/alpine.img ]'
else
    bad "alpine (no /dev/loop-control: run with --privileged)"
fi

[ $fail -eq 0 ] && echo "check-extra: all OK"
exit $fail
