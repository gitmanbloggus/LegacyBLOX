#!/bin/sh
# Build mbedTLS (TLS for the server connection) as one static library:
#   build_mbedtls.sh NAME [CC [CFLAGS...]]   -> ThirdParty/mbedtls-build/NAME/libmbed.a
# NAME: host, n900, armeabi, armeabi-v7a. The source tarball is not part of the
# repository: MBEDTLS_TAR, or mbedtls-3.*.tar.bz2 beside the repository (or in
# n900-fixup/deps/src there). Headers: ThirdParty/mbedtls-build/include
set -e
cd "$(dirname "$0")/.."
name=$1; shift
cc=${1:-cc}; [ $# -gt 0 ] && shift
top="$PWD/ThirdParty/mbedtls-build"
out="$top/$name"
[ -f "$out/libmbed.a" ] && exit 0
beside=$(cd ../.. && pwd)
tar_file=${MBEDTLS_TAR:-$(ls "$beside"/mbedtls-3.*.tar.bz2 "$beside"/n900-fixup/deps/src/mbedtls-3.*.tar.bz2 2>/dev/null | head -1)}
if [ ! -d "$top/src" ]; then
    [ -f "$tar_file" ] || { echo "mbedTLS source not found: set MBEDTLS_TAR to an mbedtls-3.x tarball"; exit 1; }
    mkdir -p "$top/src"
    tar -xjf "$tar_file" -C "$top/src" --strip-components=1
    cp -r "$top/src/include" "$top/include"
fi
echo "== mbedTLS for $name"
mkdir -p "$out/obj"
for f in "$top"/src/library/*.c; do
    o="$out/obj/$(basename "${f%.c}").o"
    echo "$cc $* -std=c99 -O2 -ffunction-sections -fdata-sections -I$top/src/include -I$top/src/library -c $f -o $o"
done | xargs -P 8 -I{} sh -c '{}'
ar=ar
case "$cc" in *gcc) maybe="${cc%gcc}ar"; command -v "$maybe" >/dev/null 2>&1 && ar="$maybe" ;; esac
"$ar" rcs "$out/libmbed.a" "$out"/obj/*.o
rm -rf "$out/obj"
