# Building DiiscordU Voice

## 1. Tools
devkitPro with devkitPPC, wut, WUPS ([WiiUPluginSystem](https://github.com/wiiu-env/WiiUPluginSystem)), WUMS and the zlib portlib, plus:
```
git clone https://github.com/wiiu-env/libmocha.git && make -C libmocha && make -C libmocha install
git clone https://github.com/wiiu-env/libnotifications.git && make -C libnotifications && make -C libnotifications install
```

## 2. Sources
The plugin compiles DiiscordU's sources directly. Put both projects side by side:
```
workspace/
  DiiscordU/          src/ and src/vendor/
  DiiscordU-Voice/    this project
```
If DiiscordU is elsewhere, pass `DCU=/path/to/DiiscordU/src`.

## 3. Patch DiiscordU (once)
The plugin needs three small engine changes. The buffer changes apply only to builds defining `DCU_VOICE_LEAN`.
```
cd DiiscordU
for p in ../DiiscordU-Voice/patches/*.patch; do patch -p1 --dry-run < "$p" || break; patch -p1 < "$p"; done
```
The dry run of a later patch happens after the earlier one is applied. "Previously applied" means you already have it.

## 4. Build
```
cd DiiscordU-Voice
export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC
export PATH=$DEVKITPPC/bin:$PATH
make -j$(nproc)              # voice-plugin/diiscordu_voice.wps
make package                 # dist/sd/ ready to copy
```
After changing patches or switching DiiscordU versions, run `make clean` first.

## Host tests (PC only, no devkitPro)
```
make test                                  # or: DCU_SRC=/path/to/DiiscordU/src bash tests/host/run_tests.sh
```
Needs g++ and zlib. They cover parsers, settings, notifications, the session and the audio device. They do **not** cover the plugin menu
or anything that needs the console.
