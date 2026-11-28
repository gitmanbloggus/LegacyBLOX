#!/bin/sh
# Start OpenBLOX on the N900: ./openblox.sh [place.rbxl]  (no place: the home screen)
# Over ssh, run it as "user" so it can reach the phone's screen (DISPLAY=:0).
cd "$(dirname "$0")"
export OB_CONTENT="${OB_CONTENT:-$PWD/content}"
export DISPLAY="${DISPLAY:-:0}"
exec ./openblox "$@"
