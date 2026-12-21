#!/usr/bin/env bash
# Builds DAVE (libdave + mlspp on Mbed TLS) from DiiscordU's vendor tree into build/libdave.a (once).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; SRC="${DCU_SRC:-$HERE/../../../DiiscordU/src}"; OUT="$HERE/build"; mkdir -p "$OUT"
[ -f "$OUT/libdave.a" ] && exit 0
DV="$SRC/vendor"
export DVINC="-I$DV/libdave/includes -I$DV/libdave/src -I$DV/mlspp/include -I$DV/mlspp/gen -I$DV/mlspp/hpke_src -I$DV/mbedtls/include -I$SRC" OUT
build() { f="$1"; g++ -std=c++17 -O1 -w -fexceptions -frtti -DWITH_MBEDTLS -DDCU_WIIU_ENTROPY $DVINC -c "$f" -o "$OUT/d_$(echo "$f" | md5sum | cut -c1-12).o"; }
export -f build
rm -f "$OUT"/d_*.o
ls "$DV"/mlspp/src/*.cpp "$DV"/mlspp/hpke_src/*.cpp "$DV"/libdave/src/*.cpp "$DV"/libdave/src/mls/*.cpp "$DV"/libdave/src/utils/*.cpp | xargs -P8 -I{} bash -c 'build {}'
ar rcs "$OUT/libdave.a" "$OUT"/d_*.o
