#!/bin/sh
# Collects corresponding source for every bundled package under a copyleft or
# custom licence (GPL, LGPL, NPSL): the Alpine build recipe and patches from
# aports 3.22-stable, plus the upstream source archives it names. gcc (libgcc,
# libstdc++) is left out: those runtime libraries are covered by the GCC Runtime
# Library Exception, and its source is ~90 MB; THIRD_PARTY.txt links to it.
# Runs in the build container after build.sh. Output: dist/sources/
set -eu
cd /src
[ -f dist/packages.txt ] || { echo "run make dist first" >&2; exit 1; }
apk add -q --no-cache abuild git >/dev/null
DB=/lib/apk/db/installed
ORIGINS=$(for pv in $(cat dist/packages.txt); do
    awk -v want="$pv" '
        /^P:/ { p = substr($0, 3) } /^V:/ { v = substr($0, 3) }
        /^L:/ { l = substr($0, 3) } /^o:/ { o = substr($0, 3) }
        /^$/  { if (p "-" v == want && (l ~ /GPL/ || l ~ /custom/) && o != "gcc") print o; p = v = l = o = "" }
    ' "$DB"
done | sort -u)
echo "copyleft origins: $ORIGINS"

W=/tmp/aports
rm -rf dist/sources
# Alpine's GitLab refuses some automated clients (HTTP 418 from GitHub Actions),
# so use the official GitHub mirror first and GitLab as the fallback.
cloned=
for url in https://github.com/alpinelinux/aports.git https://gitlab.alpinelinux.org/alpine/aports.git; do
    rm -rf "$W"
    if git clone -q --depth 1 --filter=blob:none --sparse -b 3.22-stable "$url" "$W"; then
        cloned=$url; break
    fi
done
[ -n "$cloned" ] || { echo "could not clone aports" >&2; exit 1; }
echo "aports from $cloned at $(git -C "$W" rev-parse --short HEAD)"
for o in $ORIGINS; do
    for repo in main community; do
        (cd "$W" && git sparse-checkout add "$repo/$o" >/dev/null 2>&1) || true
    done
done
mkdir -p dist/sources
export SRCDEST=/tmp/distfiles; mkdir -p "$SRCDEST"
# abuild falls back to Alpine's copy of each upstream archive if upstream fails.
export DISTFILES_MIRROR=https://distfiles.alpinelinux.org/distfiles/v3.22
for o in $ORIGINS; do
    d=$(ls -d "$W"/main/"$o" "$W"/community/"$o" 2>/dev/null | head -1)
    [ -n "$d" ] || { echo "missing aport for $o" >&2; exit 1; }
    (cd "$d" && abuild -F fetch >/dev/null 2>&1) || { echo "fetch failed for $o" >&2; exit 1; }
    mkdir -p "dist/sources/$o"
    cp -R "$d"/. "dist/sources/$o/aport"
    # shellcheck disable=SC1091
    # APKBUILDs expect unset variables to be empty.
    ( set +u; cd "$d"; . ./APKBUILD
      for s in $source; do
          case "$s" in *://*) ;; *) continue ;; esac   # local patches are in aport/
          f=${s%%::*}; [ "$f" != "$s" ] || f=${s##*/}
          cp "$SRCDEST/$f" "/src/dist/sources/$o/" || { echo "missing $f for $o" >&2; exit 1; }
      done ) || exit 1
done
echo "== sources"
du -sh dist/sources/*
