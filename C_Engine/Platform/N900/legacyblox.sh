#!/bin/sh
# Start LegacyBLOX on the N900: legacyblox.sh [place.rbxl]  (no place: the home screen)
# The client content folder is looked for beside this script, then in
# MyDocs/legacyblox/content. Over ssh, run it as "user" to reach the screen.
here=$(cd "$(dirname "$0")" && pwd)
if [ -z "$OB_CONTENT" ]; then
    OB_CONTENT="$here/content"
    [ -d "$OB_CONTENT" ] || OB_CONTENT="$HOME/MyDocs/legacyblox/content"
    export OB_CONTENT
fi
export DISPLAY="${DISPLAY:-:0}"
cd "$here" && exec ./legacyblox "$@"
