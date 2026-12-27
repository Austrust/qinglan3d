#!/bin/sh
# Place next to the usr/ tree extracted from the deb and any missing runtime packages.
set -eu
root=$(dirname -- "$(readlink -f -- "$0")")
libs="$root/usr/lib/x86_64-linux-gnu"
if [ -d "$libs" ]; then
    export LD_LIBRARY_PATH="$libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
exec "$root/usr/bin/qinglan3d" "$@"
