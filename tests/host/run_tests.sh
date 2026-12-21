#!/usr/bin/env bash
# Host tests for DiiscordU Voice: a PC compiler (g++, zlib) is all that is needed. DiiscordU's sources are found at $DCU_SRC
# (default: ../../../DiiscordU/src). Mbed TLS, Opus and DAVE are built once into build/ (about a minute) and reused.
#   bash tests/host/run_tests.sh            all tests
#   bash tests/host/run_tests.sh parse skim only these (names without "test_")
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/../.."
SRC="${DCU_SRC:-$ROOT/../DiiscordU/src}"
[ -d "$SRC" ] || { echo "DiiscordU sources not found at $SRC (set DCU_SRC)"; exit 2; }
OUT="$HERE/build"; mkdir -p "$OUT"
V="$ROOT/voice-plugin/src"; AB="$ROOT/audiobridge"; DV="$SRC/vendor"
export DCU_SRC="$SRC"
INC="-I$SRC -I$SRC/net -I$DV -I$DV/stb -I$DV/mbedtls/include -I$DV/opus/include -I$DV/webrtc-aecm -I$DV/libdave/includes -I$DV/libdave/src -I$DV/mlspp/include -I$DV/mlspp/gen -I$DV/mlspp/hpke_src -I$AB/include -I$AB/core"
DEFS="-DDCU_TLS_MBEDTLS -DWITH_MBEDTLS -DAB_SDK_HOST"
CXX="g++ -std=c++17 -O1 -g -w -pthread -fexceptions -frtti $DEFS $INC"

# ---- libraries (once)
if [ ! -f "$OUT/libjson.a" ]; then
  g++ -std=c++17 -O2 -w $INC -c "$SRC/util/json_safe.cpp" -o "$OUT/j.o" && ar rcs "$OUT/libjson.a" "$OUT/j.o"
fi
if [ ! -f "$OUT/libvendor.a" ]; then
  rm -f "$OUT"/v_*.o
  ls "$DV"/mbedtls/library/*.c | xargs -P8 -I{} sh -c 'gcc -O2 -w -I'"$DV"'/mbedtls/include -I'"$DV"'/mbedtls/library -c {} -o '"$OUT"'/v_$(basename {} .c).o'
  ar rcs "$OUT/libvendor.a" "$OUT"/v_*.o
fi
"$HERE/build_audio_libs.sh"
"$HERE/build_dave_lib.sh"

LIBS="$OUT/libdave.a $OUT/libaudio.a $OUT/libjson.a $OUT/libvendor.a -lz"
DCU_NET="$SRC/net/http.cpp $SRC/net/ws_client.cpp $SRC/net/ws_frame.cpp $SRC/net/secure_conn.cpp $SRC/net/tcp.cpp $SRC/net/udp.cpp $SRC/net/resolver.cpp $SRC/net/dns_client.cpp $SRC/net/tls_conn.cpp $SRC/net/tls_roots.cpp"
DCU_VOICE="$SRC/voice/video.cpp $SRC/voice/video_send.cpp $SRC/voice/voice_client.cpp $SRC/voice/dave_session.cpp $SRC/voice/engine.cpp $SRC/voice/echo_canceller.cpp $SRC/voice/rate_converter.cpp $SRC/voice/rtp.cpp $SRC/voice/voice_proto.cpp"
DCU_DISCORD="$SRC/discord/api.cpp $SRC/discord/rate_limit.cpp $SRC/discord/parse.cpp $SRC/discord/upload.cpp $SRC/discord/cdn.cpp $SRC/discord/gateway.cpp $SRC/discord/presence.cpp $SRC/plugins/registry.cpp $SRC/plugins/plugins.cpp $SRC/plugins/builtin.cpp $SRC/util/shots.cpp $SRC/util/log.cpp $SRC/auth/token_storage.cpp $SRC/auth/token_store.cpp"
PLUGIN="$V/dv_notify.cpp $V/dv_library.cpp $V/dv_account.cpp $V/dv_config.cpp $V/dv_parse.cpp $V/dv_version.cpp $V/dv_skim.cpp $V/dv_session.cpp $V/dv_stubs.cpp $V/dv_audio_bridge.cpp $V/dv_browser.cpp"
ABSDK="$AB/sdk/src/audiobridge_client.cpp $AB/core/ab_util.cpp"

declare -A SOURCES=(
  [text]=""
  [parse]="$V/dv_parse.cpp"
  [skim]="$V/dv_skim.cpp $SRC/discord/gateway.cpp"
  [account]="$V/dv_account.cpp $SRC/auth/token_storage.cpp $SRC/auth/token_store.cpp $SRC/net/tls_conn.cpp $SRC/net/tls_roots.cpp $SRC/net/secure_conn.cpp $SRC/net/tcp.cpp $SRC/net/resolver.cpp $SRC/net/dns_client.cpp $SRC/util/log.cpp"
  [library]="$PLUGIN $DCU_DISCORD $DCU_NET $DCU_VOICE $ABSDK"
  [audio_bridge]="$V/dv_audio_bridge.cpp $AB/core/ab_core.cpp $ABSDK $SRC/voice/engine.cpp $SRC/voice/echo_canceller.cpp $SRC/voice/rate_converter.cpp $SRC/util/log.cpp"
  [session]="$PLUGIN $DCU_DISCORD $DCU_NET $DCU_VOICE $ABSDK"
  [browser]="$PLUGIN $DCU_DISCORD $DCU_NET $DCU_VOICE $ABSDK"
  [notify]="$V/dv_notify.cpp"
)
ALL="text parse skim account library audio_bridge session browser notify"
WANT="${*:-$ALL}"
FAIL=0
for t in $WANT; do
  echo "== test_$t"
  $CXX -o "$OUT/test_$t" "$HERE/test_$t.cpp" ${SOURCES[$t]} $LIBS
  if ! timeout 180 "$OUT/test_$t"; then FAIL=1; fi
done
[ "$FAIL" = 0 ] && echo "ALL HOST TESTS PASSED" || { echo "SOME HOST TESTS FAILED"; exit 1; }
