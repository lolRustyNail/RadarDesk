#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
# Xvfb isolation is supplied by CTest; this real WM makes native EWMH move,
# resize and maximize operations observable without touching a user desktop.
openbox --sm-disable >/dev/null 2>&1 &
wm=$!
trap 'kill "$wm" 2>/dev/null || true' EXIT
ready=0
for i in $(seq 1 30); do
    if xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q 'window id #'; then
        ready=1; break
    fi
    sleep 0.1
done
if [ "$ready" -ne 1 ]; then
    echo "Native X11 window manager failed to start" >&2
    exit 1
fi
"$@"
