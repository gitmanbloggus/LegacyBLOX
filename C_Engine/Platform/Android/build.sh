#!/bin/sh
# Build OpenBLOX for Android 1.6+ (API 4) without Gradle:
#   native code (ndk-build) -> Java (javac against API 4) -> dex (dx) -> APK (aapt)
#   -> zipalign -> sign (v1/JAR signature, which Android 1.6 understands).
#
# Needs (paths can be overridden):
#   ANDROID_NDK    an NDK that still has platforms/android-4 (r10e)
#   ANDROID_JAR    android.jar of API 4 (android-1.6_r03)
#   BUILD_TOOLS    build-tools with aapt, dx, zipalign, apksigner (30.0.3)
#   KEYSTORE       signing keystore (a debug key is created if missing)
# Output: build/legacyblox.apk, or build/legacyblox-editor.apk
#
# CLIENT_CONTENT=/path/to/content puts the client content inside the app, so
# nothing has to be copied to the device: build/legacyblox-full.apk (and
# legacyblox-editor-full.apk). Those files are Roblox's: don't publish them.
set -e
cd "$(dirname "$0")"
# The tools sit beside the repository, or in the n900-fixup folder beside it
BESIDE="$(cd ../../../.. && pwd)"
SDK="${ANDROID_SDK:-$BESIDE/android-sdk}"
[ -d "$SDK" ] || [ -n "$ANDROID_SDK" ] || SDK="$BESIDE/n900-fixup/android-sdk"
ANDROID_NDK="${ANDROID_NDK:-$SDK/android-ndk-r10e}"
ANDROID_JAR="${ANDROID_JAR:-$SDK/android-1.6_r03-linux/android.jar}"
BUILD_TOOLS="${BUILD_TOOLS:-$SDK/android-11}"
KEYSTORE="${KEYSTORE:-$SDK/openblox-debug.keystore}"
OUT=build
# "build.sh editor": the editor app, from the same sources
if [ "$1" = editor ]; then
    APK=legacyblox-editor; MANIFEST=AndroidManifest-editor.xml; RES=res-editor; OBJ=obj-editor; LIB=lib-editor
    NATIVE_FLAGS=-DOB_EDITOR_APP
else
    APK=legacyblox; MANIFEST=AndroidManifest.xml; RES=res; OBJ=obj; LIB=lib
    NATIVE_FLAGS=
fi

if [ -n "$CLIENT_CONTENT" ]; then
    # (a relative path is from where this was run)
    case "$CLIENT_CONTENT" in /*) ;; *) CLIENT_CONTENT="$OLDPWD/$CLIENT_CONTENT" ;; esac
    for need in textures/Surfaces.png fonts/character.rbxm; do
        [ -f "$CLIENT_CONTENT/$need" ] || { echo "$CLIENT_CONTENT has no $need" >&2; exit 1; }
    done
    OUTPUT=$APK-full
else
    OUTPUT=$APK
fi

# TLS, built once from the mbedTLS source
NDK_GCC="$ANDROID_NDK/toolchains/arm-linux-androideabi-4.9/prebuilt/linux-x86_64/bin/arm-linux-androideabi-gcc"
sh ../../tools/build_mbedtls.sh armeabi-v7a "$NDK_GCC" --sysroot="$ANDROID_NDK/platforms/android-4/arch-arm" -march=armv7-a -mfloat-abi=softfp
sh ../../tools/build_mbedtls.sh armeabi "$NDK_GCC" --sysroot="$ANDROID_NDK/platforms/android-4/arch-arm" -march=armv5te -mthumb

echo "== native code"
(cd jni && "$ANDROID_NDK/ndk-build" -j8 NDK_PROJECT_PATH=.. APP_BUILD_SCRIPT=Android.mk \
    NDK_APPLICATION_MK=Application.mk NDK_OUT=../$OUT/$OBJ NDK_LIBS_OUT=../$OUT/$LIB APP_CPPFLAGS="$NATIVE_FLAGS")

echo "== java"
rm -rf $OUT/classes $OUT/apk $OUT/unsigned.apk
mkdir -p $OUT/classes $OUT/dex $OUT/apk
# aapt only accepts a manifest with this name
mkdir -p $OUT/manifest-$APK
cp $MANIFEST $OUT/manifest-$APK/AndroidManifest.xml
javac -nowarn -source 8 -target 8 -bootclasspath "$ANDROID_JAR" -d $OUT/classes \
    $(find java -name '*.java') 2>&1 | grep -v -e 'warning: \[options\]' -e '^[0-9]* warning' || true
# dx rather than d8: this d8 crashes on these classes under a current JDK
"$BUILD_TOOLS/dx" --dex --min-sdk-version=4 --output=$OUT/dex/classes.dex $OUT/classes

echo "== apk"
"$BUILD_TOOLS/aapt" package -f -M $OUT/manifest-$APK/AndroidManifest.xml -S $RES -I "$ANDROID_JAR" -F $OUT/unsigned.apk
cp $OUT/dex/classes.dex $OUT/apk/
mkdir -p $OUT/apk/lib
cp -r $OUT/$LIB/armeabi $OUT/$LIB/armeabi-v7a $OUT/apk/lib/
INSIDE="classes.dex lib"
if [ -n "$CLIENT_CONTENT" ]; then
    echo "== content"
    mkdir -p $OUT/apk/assets/content
    for folder in fonts music sky textures ui; do
        [ -d "$CLIENT_CONTENT/$folder" ] && cp -r "$CLIENT_CONTENT/$folder" $OUT/apk/assets/content/
    done
    # the sounds as the game plays them (converting the footsteps needs ffmpeg)
    [ -d "$CLIENT_CONTENT/sounds" ] && sh ../../tools/convert_sounds.sh "$CLIENT_CONTENT" $OUT/apk/assets/content/sounds
    INSIDE="$INSIDE assets"
fi
(cd $OUT/apk && zip -q -r ../unsigned.apk $INSIDE)
"$BUILD_TOOLS/zipalign" -f 4 $OUT/unsigned.apk $OUT/aligned.apk

if [ ! -f "$KEYSTORE" ]; then
    echo "== creating a debug signing key: $KEYSTORE"
    keytool -genkeypair -keystore "$KEYSTORE" -storepass android -keypass android -alias openblox \
        -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=OpenBLOX debug" >/dev/null 2>&1
fi
"$BUILD_TOOLS/apksigner" sign --ks "$KEYSTORE" --ks-pass pass:android --ks-key-alias openblox \
    --min-sdk-version 4 --v1-signing-enabled true --v2-signing-enabled false --v3-signing-enabled false \
    --out $OUT/$OUTPUT.apk $OUT/aligned.apk
ls -la $OUT/$OUTPUT.apk
