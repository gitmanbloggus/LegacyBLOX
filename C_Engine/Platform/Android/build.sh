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
# Output: build/legacyblox.apk
set -e
cd "$(dirname "$0")"
SDK="${ANDROID_SDK:-$(cd ../../../.. && pwd)/android-sdk}"
ANDROID_NDK="${ANDROID_NDK:-$SDK/android-ndk-r10e}"
ANDROID_JAR="${ANDROID_JAR:-$SDK/android-1.6_r03-linux/android.jar}"
BUILD_TOOLS="${BUILD_TOOLS:-$SDK/android-11}"
KEYSTORE="${KEYSTORE:-$SDK/openblox-debug.keystore}"
OUT=build

echo "== native code"
(cd jni && "$ANDROID_NDK/ndk-build" -j8 NDK_PROJECT_PATH=.. APP_BUILD_SCRIPT=Android.mk \
    NDK_APPLICATION_MK=Application.mk NDK_OUT=../$OUT/obj NDK_LIBS_OUT=../$OUT/lib)

echo "== java"
mkdir -p $OUT/classes $OUT/dex $OUT/apk
javac -nowarn -source 8 -target 8 -bootclasspath "$ANDROID_JAR" -d $OUT/classes \
    $(find java -name '*.java') 2>&1 | grep -v -e 'warning: \[options\]' -e '^[0-9]* warning' || true
# dx rather than d8: this d8 crashes on these classes under a current JDK
"$BUILD_TOOLS/dx" --dex --min-sdk-version=4 --output=$OUT/dex/classes.dex $OUT/classes

echo "== apk"
"$BUILD_TOOLS/aapt" package -f -M AndroidManifest.xml -S res -I "$ANDROID_JAR" -F $OUT/unsigned.apk
cp $OUT/dex/classes.dex $OUT/apk/
mkdir -p $OUT/apk/lib
cp -r $OUT/lib/armeabi $OUT/lib/armeabi-v7a $OUT/apk/lib/
(cd $OUT/apk && zip -q -r ../unsigned.apk classes.dex lib)
"$BUILD_TOOLS/zipalign" -f 4 $OUT/unsigned.apk $OUT/aligned.apk

if [ ! -f "$KEYSTORE" ]; then
    echo "== creating a debug signing key: $KEYSTORE"
    keytool -genkeypair -keystore "$KEYSTORE" -storepass android -keypass android -alias openblox \
        -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=OpenBLOX debug" >/dev/null 2>&1
fi
"$BUILD_TOOLS/apksigner" sign --ks "$KEYSTORE" --ks-pass pass:android --ks-key-alias openblox \
    --min-sdk-version 4 --v1-signing-enabled true --v2-signing-enabled false --v3-signing-enabled false \
    --out $OUT/legacyblox.apk $OUT/aligned.apk
ls -la $OUT/legacyblox.apk
