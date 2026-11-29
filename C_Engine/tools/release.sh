#!/bin/sh
# Build the files for a release into C_Engine/release/:
#   LegacyBLOX-VERSION.apk        Android 1.6+
#   LegacyBLOX-Editor-VERSION.apk the editor, for tablets
#   legacyblox_VERSION_armel.deb  Nokia N900
# Neither contains Roblox's client content: players supply that themselves (see
# the README). The server is built from source (make server).
set -e
cd "$(dirname "$0")/.."
version=$(sed -n 's/^#define LB_VERSION *"\(.*\)"/\1/p' CoreEngine/version.h)
rm -rf release && mkdir -p release
make n900
sh Platform/Android/build.sh
cp Platform/Android/build/legacyblox.apk "release/LegacyBLOX-$version.apk"
sh Platform/Android/build.sh editor
cp Platform/Android/build/legacyblox-editor.apk "release/LegacyBLOX-Editor-$version.apk"
pkg=release/pkg
mkdir -p $pkg/DEBIAN $pkg/opt/legacyblox $pkg/usr/share/applications/hildon $pkg/usr/share/icons/hicolor/64x64/apps
arm-linux-gnueabi-strip -o $pkg/opt/legacyblox/legacyblox Makefiles/build_n900/legacyblox
cp Platform/N900/legacyblox.sh $pkg/opt/legacyblox/
cp Platform/N900/package/legacyblox.desktop $pkg/usr/share/applications/hildon/
cp Platform/N900/package/legacyblox.png $pkg/usr/share/icons/hicolor/64x64/apps/
chmod 755 $pkg/opt/legacyblox/legacyblox $pkg/opt/legacyblox/legacyblox.sh
cat > $pkg/DEBIAN/control <<CONTROL
Package: legacyblox
Version: $version
Architecture: armel
Maintainer: LegacyBLOX
Section: user/games
Priority: optional
Recommends: libgles1-sgx-img
Description: Play old Roblox places
 A player for Roblox places from around 2005-2011, solo or online. Needs a
 Roblox client's content folder in MyDocs/legacyblox/content.
CONTROL
dpkg-deb --root-owner-group -Zgzip -b $pkg "release/legacyblox_${version}_armel.deb" >/dev/null
rm -rf $pkg
ls -l release
