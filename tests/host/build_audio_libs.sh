#!/usr/bin/env bash
# Builds Opus (fixed point) + WebRTC AECM from DiiscordU's vendor tree into build/libaudio.a (once).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; SRC="${DCU_SRC:-$HERE/../../../DiiscordU/src}"; OUT="$HERE/build"; mkdir -p "$OUT"
[ -f "$OUT/libaudio.a" ] && exit 0
OP="$SRC/vendor/opus"; AE="$SRC/vendor/webrtc-aecm"
OPINC="-I$OP -I$OP/include -I$OP/celt -I$OP/silk -I$OP/silk/fixed -I$OP/src"
rm -f "$OUT"/a_*.o
build() { f="$1"; o="$OUT/a_$(echo "$f" | md5sum | cut -c1-12).o"; case "$f" in *.cpp) g++ -std=c++17 -O2 -w -I"$AE" -c "$f" -o "$o";; *) gcc -O2 -w -DHAVE_CONFIG_H $OPINC -I"$AE" -c "$f" -o "$o";; esac; }
export -f build; export OUT OPINC AE
{ ls "$OP"/celt/*.c "$OP"/silk/*.c "$OP"/silk/fixed/*.c "$OP"/src/*.c; find "$AE" -name '*.c' -o -name '*.cpp'; } | xargs -P8 -I{} bash -c 'build {}'
ar rcs "$OUT/libaudio.a" "$OUT"/a_*.o
