#!/bin/sh
# Smoke-tests every wrapper in the built app folder (run in a glibc ARMv7 container
# with the SD layout at /mnt/SDCARD). Catches broken wrappers, missing libraries and
# wrappers that recurse (bin/ shadows system commands).
ulimit -u 300 2>/dev/null
B=/mnt/SDCARD/App/FieldKit/bin
fail=0
for w in "$B"/*; do
    name=${w##*/}
    case "$name" in
        busybox) args="--help" ;;
        sh|ash) args="-c true" ;;
        dropbear|dropbearkey|dbclient|ssh|sftp-server|scp|socat) args="-h" ;;
        tmux|tcpdump|tor) args="--version" ;;
        git) args="--version" ;;
        # git's server commands: "not a git repository" (exit 128) means they ran.
        git-*) args="/nonexistent-repo" ;;
        *) args="--help" ;;
    esac
    timeout 20 "$w" $args >/dev/null 2>&1 </dev/null
    rc=$?
    case "$name" in git-*) [ $rc -eq 128 ] && rc=0 ;; esac
    if [ $rc -eq 124 ] || [ $rc -eq 126 ] || [ $rc -eq 127 ] || [ $rc -ge 128 ]; then
        echo "FAIL $name (rc=$rc)"; fail=1
    fi
done
/mnt/SDCARD/App/FieldKit/fieldkit --version >/dev/null || { echo "FAIL fieldkit"; fail=1; }
[ $fail -eq 0 ] && echo "check-dist: all $(ls "$B" | wc -l) wrappers OK"
exit $fail
