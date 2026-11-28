#!/bin/sh
# Copy the UI images OpenBLOX uses from the official ROBLOX 1.0 Android APK into a
# content folder (they are Roblox's, so they are not part of this repository):
#   tools/extract_apk_ui.sh ROBLOX_v1.0.apk path/to/content
# Writes <content>/ui/: home_bkg.png (home screen background),
# placeholder.png (the "R" icon, for places without a snapshot yet), roblox_logo.png.
set -e
APK="$1"
CONTENT="$2"
if [ -z "$APK" ] || [ -z "$CONTENT" ]; then
    echo "usage: $0 ROBLOX_v1.0.apk content-folder" >&2
    exit 1
fi
mkdir -p "$CONTENT/ui"
for f in home_bkg.png roblox_logo.png; do
    unzip -p "$APK" "res/drawable/$f" > "$CONTENT/ui/$f"
    echo "$CONTENT/ui/$f"
done
unzip -p "$APK" "res/drawable/crate.png" > "$CONTENT/ui/placeholder.png"
echo "$CONTENT/ui/placeholder.png"
