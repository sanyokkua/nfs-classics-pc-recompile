#!/bin/bash
# Apple's Command Line Tools (clang, python3, make, git): present -> exit 0. Missing -> the system's install dialog, then wait until
# clang is there (NFSPC_CLT_WAIT seconds, default 3600); still missing -> exit 1. Progress lines "N text" go to $1.
# Extracted from github.com/sanyokkua/nfsu2-xbox-port's installer/clt.sh (GPL-3.0-or-later); adapted from NFSU2Deadware's
# tools/dmg/clt.sh (MIT, LICENSES/MIT-NFSU2Deadware.txt).
PROG="${1:-/dev/null}"
clt_ok() { xcode-select -p >/dev/null 2>&1 && xcrun -f clang++ >/dev/null 2>&1 && [ -x /usr/bin/python3 ] && /usr/bin/python3 -c '' 2>/dev/null; }
clt_ok && exit 0
echo "1 Install Apple's Command Line Tools in the system dialog; the installer waits" >> "$PROG"
xcode-select --install >/dev/null 2>&1
TITLE="Need for Speed Classics PC"
[ -n "${NFSPC_NO_UI:-}" ] || /usr/bin/osascript -e "display dialog \"$TITLE is built on your Mac with Apple's Command Line Tools. Click Install in the system dialog; the installer goes on by itself when they are there.\" buttons {\"OK\"} default button \"OK\" with title \"$TITLE\"" >/dev/null 2>&1 &
waited=0
until clt_ok; do
  if (( waited >= ${NFSPC_CLT_WAIT:-3600} )); then
    echo "100 ERROR: Apple's Command Line Tools are not installed (Terminal: xcode-select --install)" >> "$PROG"
    exit 1
  fi
  sleep 5; waited=$((waited + 5))
done
