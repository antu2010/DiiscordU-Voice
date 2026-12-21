# DiiscordU Voice: top-level build. Same layout as Ufin-BGM (a plugin folder + a vendored AudioBridge + host tests).
#   make            builds libaudiobridge and the plugin           (needs devkitPro, WUPS, wut, libmocha: BUILDING.md)
#   make test       host tests on a PC (no devkitPro): text, parsers, accounts, skimmer, session, audio device, menu logic
#   make package    dist/sd/ ready to copy to the SD card (the plugin; the AudioBridge MODULE is installed from its own repository)
.PHONY: all sdk plugin package test clean check-env
all: sdk plugin
sdk:
	$(MAKE) -C audiobridge/sdk
plugin: sdk
	$(MAKE) -C voice-plugin
package: all
	mkdir -p dist/sd/wiiu/environments/aroma/plugins
	cp voice-plugin/diiscordu_voice.wps dist/sd/wiiu/environments/aroma/plugins/
	@echo "Copy dist/sd/* to the SD card. Also needed: the AudioBridge module (homebrew_audiobridge.wms) and DiiscordU itself (for the sign-in)."
test:
	bash tests/host/run_tests.sh
check-env:
	bash audiobridge/tools/verify-toolchain.sh
clean:
	-$(MAKE) -C voice-plugin clean
	-$(MAKE) -C audiobridge/sdk clean
	rm -rf dist tests/host/build
