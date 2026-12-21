# WiiU-AudioBridge

AudioBridge is a shared audio service for Aroma plugins. Its WUMS module owns the Wii U audio output/microphone interfaces, while `libaudiobridge` gives WUPS plugins a stable C API for submitting PCM streams and subscribing to microphone capture.

## Repository layout

- `module/` — Aroma WUMS module (`homebrew_audiobridge.wms`).
- `sdk/` and `include/audiobridge/` — client SDK and public C API (`libaudiobridge.a`).
- `core/` — platform-independent mixer, stream registry, rings and microphone fan-out.
- `examples/` — standalone PCM-output and microphone test plugins.
- `tests/host/` — PC-side engine and SDK tests.
- `docs/` — architecture, API, verification ledger and hardware test plan.
- `tools/` — toolchain and export checks.

## Build

See [BUILDING.md](BUILDING.md) for devkitPro/WUT/WUMS/WUPS prerequisites and installation. The usual sequence is:

```sh
make host-tests
make check-env
make all
make package
```

`make all` builds the module, the local SDK archive and example plugins. The examples link directly against `sdk/libaudiobridge.a`; normal builds do not install anything into `$DEVKITPRO/portlibs` and do not need sudo. `make package` puts the module and test plugins under `dist/sd/` for copying to an SD card. The examples are test clients, not required by plugins that consume the SDK. `make sdk-install` remains available only as an optional convenience for external projects that require a global portlibs installation.

## API

Plugin authors include `audiobridge/audiobridge.h` and link `-laudiobridge`. See [docs/API.md](docs/API.md) and [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

The verification document distinguishes host-tested behaviour, toolchain/API assumptions and hardware observations. Check it and the hardware test plan before relying on a particular console/game combination.
