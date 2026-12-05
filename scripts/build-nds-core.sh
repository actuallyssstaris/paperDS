#!/bin/sh
# Builds desmume2015 (Nintendo DS) for the host or the Kobo.
# Picked because it has a 32-bit ARM JIT; melonDS's JIT is 64-bit only.
# platform=armv-* turns the JIT on regardless of the build host.
set -e
. "$(dirname "$0")/pins.sh"

TARGET="${1:-kobo}"
SRC="${SRC:-third_party/desmume2015}"

koboy_fetch_pinned desmume2015 "$SRC"

MK="-C $SRC/desmume -f Makefile.libretro"
make $MK clean >/dev/null 2>&1 || true

case "$TARGET" in
    host)
        OUT="${OUT:-build/desmume2015_libretro_host.so}"
        export CC="${CC:-cc}" CXX="${CXX:-c++}"
        make $MK platform=unix DESMUME_JIT=0 -j"$(nproc)"
        ;;
    kobo)
        CROSS="${CROSS:-arm-linux-gnueabihf-}"
        OUT="${OUT:-build/desmume2015_libretro_arm.so}"
        export CC="${CROSS}gcc" CXX="${CROSS}g++" AR="${CROSS}ar"
        export CXXFLAGS="-march=armv7-a -mtune=cortex-a53 -mfpu=neon"
        export CFLAGS="$CXXFLAGS -marm -mfloat-abi=hard"
        export LDFLAGS="-static-libgcc -static-libstdc++"
        make $MK platform=armv-hardfloat-neon -j"$(nproc)"
        ;;
    *) echo "usage: $0 [host|kobo]" >&2; exit 1 ;;
esac
mkdir -p "$(dirname "$OUT")"
cp "$SRC"/desmume/desmume2015_libretro.so "$OUT"
if [ "$TARGET" = kobo ]; then
    "${CROSS}strip" "$OUT" || true
    READELF="${CROSS}readelf" sh scripts/verify-core.sh "$OUT"
fi
echo "built $TARGET core: $OUT"
