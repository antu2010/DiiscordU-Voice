#!/usr/bin/env bash
# Type-checks the console-only sources (menu glue + plugin entry) against a stand-in for the WUPS headers. A PC check of OUR code: it cannot
# prove that the real WUPS API accepts it -- that needs the real devkitPro build (BUILDING.md).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; ROOT="$HERE/../.."; SRC="${DCU_SRC:-$ROOT/../DiiscordU/src}"; DV="$SRC/vendor"
INC="-I$HERE -I$ROOT/voice-plugin/src -I$SRC -I$SRC/net -I$DV -I$DV/mbedtls/include -I$DV/opus/include -I$ROOT/audiobridge/include -I$ROOT/audiobridge/core"
for f in dv_ui.cpp main.cpp; do g++ -std=c++20 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -DDCU_TLS_MBEDTLS $INC "$ROOT/voice-plugin/src/$f"; done
echo "check_ui: ok"
