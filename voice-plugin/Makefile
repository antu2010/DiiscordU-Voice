# DiiscordU Voice (WUPS plugin) -> diiscordu_voice.wps
#
# It compiles the SAME DiiscordU sources the app uses (REST client with rate limiting, gateway, voice client, DAVE end-to-end encryption,
# Opus, echo canceller, TLS, account decryption) straight from $(DCU), nothing is copied or changed, and links the local
# libaudiobridge (../audiobridge/sdk) instead of DiiscordU's mic.rpl + SDL audio. Not compiled at all: the UI (ImGui, SDL), the
# video decoder/camera/encoder (dv_stubs.cpp answers "none"), messages, images, settings of the app.
#
#   make                          builds the plugin (needs devkitPro + WUPS + wut + libmocha, see BUILDING.md)
#   make DCU=/path/to/DiiscordU/src   if DiiscordU is not the sibling folder ../../DiiscordU
#   make SDROOT=\"/vol/external01\"   if your plugin sandbox mounts the SD card without the "fs:" prefix
#   make test                     host-side tests (a PC compiler; no devkitPro)
#
# VERIFY: WUPS flags follow Ufin-BGM's Makefile (which follows wiiu-env/WiiUPluginSystem's example plugin). DiiscordU's per-file flags
# for the vendored libraries mirror its CMakeLists.txt. Compare both if linking fails. This Makefile has NOT been run on a devkitPro
# toolchain by its author: see BUILDING.md "What was and was not verified".
.SUFFIXES:
HOST_ONLY_GOALS := clean help test
ifeq ($(strip $(MAKECMDGOALS)),)
NEEDS_WIIU_TOOLCHAIN := yes
else ifneq ($(strip $(filter-out $(HOST_ONLY_GOALS),$(MAKECMDGOALS))),)
NEEDS_WIIU_TOOLCHAIN := yes
else
NEEDS_WIIU_TOOLCHAIN :=
endif
ifeq ($(NEEDS_WIIU_TOOLCHAIN),yes)
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=/opt/devkitpro")
endif
DEVKITPPC ?= $(DEVKITPRO)/devkitPPC
export DEVKITPPC
include $(DEVKITPRO)/wups/share/wups_rules
endif
CC  := $(DEVKITPPC)/bin/powerpc-eabi-gcc
CXX := $(DEVKITPPC)/bin/powerpc-eabi-g++
WUT_ROOT  := $(DEVKITPRO)/wut
WUMS_ROOT := $(DEVKITPRO)/wums
WUPS_ROOT := $(DEVKITPRO)/wups
PORTLIBS_WIIU := $(DEVKITPRO)/portlibs/wiiu
PORTLIBS_PPC := $(DEVKITPRO)/portlibs/ppc

DCU ?= ../../DiiscordU/src
AB  := ../audiobridge
V   := $(DCU)/vendor

TARGET := diiscordu_voice
BUILD  := build
MACHDEP ?= -DESPRESSO -mcpu=750 -meabi -mhard-float

PLUGIN_SRC := src/dv_notify.cpp src/main.cpp src/dv_account.cpp src/dv_audio_bridge.cpp src/dv_browser.cpp src/dv_config.cpp src/dv_library.cpp \
              src/dv_parse.cpp src/dv_session.cpp src/dv_skim.cpp src/dv_stubs.cpp src/dv_ui.cpp src/dv_version.cpp

# DiiscordU, unchanged. (util/version.cpp is replaced by src/dv_version.cpp: it needs a CMake-generated header.)
DCU_CPP := $(addprefix $(DCU)/,\
    discord/api.cpp discord/rate_limit.cpp discord/parse.cpp discord/upload.cpp discord/cdn.cpp discord/gateway.cpp discord/presence.cpp \
    plugins/registry.cpp plugins/plugins.cpp plugins/builtin.cpp \
    util/shots.cpp util/log.cpp util/json_safe.cpp \
    auth/token_storage.cpp auth/token_store.cpp \
    net/http.cpp net/ws_client.cpp net/ws_frame.cpp net/secure_conn.cpp net/tcp.cpp net/udp.cpp net/resolver.cpp net/dns_client.cpp net/tls_conn.cpp net/tls_roots.cpp \
    voice/video.cpp voice/video_send.cpp voice/voice_client.cpp voice/engine.cpp voice/echo_canceller.cpp voice/rate_converter.cpp voice/rtp.cpp voice/voice_proto.cpp)
DAVE_CPP := $(DCU)/voice/dave_session.cpp $(wildcard $(V)/mlspp/src/*.cpp $(V)/mlspp/hpke_src/*.cpp $(V)/libdave/src/*.cpp $(V)/libdave/src/mls/*.cpp $(V)/libdave/src/utils/*.cpp)
MBEDTLS_C := $(wildcard $(V)/mbedtls/library/*.c)
OPUS_C := $(wildcard $(V)/opus/celt/*.c $(V)/opus/silk/*.c $(V)/opus/silk/fixed/*.c $(V)/opus/src/*.c)
AECM_C := $(shell find $(V)/webrtc-aecm -name '*.c' 2>/dev/null)
AECM_CPP := $(shell find $(V)/webrtc-aecm -name '*.cpp' 2>/dev/null)

OBJ = $(addprefix $(BUILD)/,$(addsuffix .o,$(subst /,_,$(subst ..,_,$(1)))))
OBJS := $(call OBJ,$(PLUGIN_SRC) $(DCU_CPP) $(DAVE_CPP) $(MBEDTLS_C) $(OPUS_C) $(AECM_C) $(AECM_CPP))

# DCU_VOICE_LEAN: the voice Engine's ~330 KB of buffers are allocated per call and freed after it (needs DiiscordU's lean-engine patch)
# EXTRA_DEFS: e.g. `make EXTRA_DEFS="-DDCU_VOICE_CONTROL_STACK_KB=768 -DDCU_VOICE_MEDIA_STACK_KB=512"` to undo the smaller voice stacks
DEFS := -D__WIIU__ -D__WUT__ -D__WUPS__ -DDCU_TLS_MBEDTLS -DDCU_VOICE_LEAN $(EXTRA_DEFS)
ifdef SDROOT
DEFS += -DDV_SD_ROOT=$(SDROOT)
endif
INCLUDE := -Isrc -I$(DCU) -I$(DCU)/net -I$(V) -I$(V)/mbedtls/include -I$(V)/opus/include -I$(V)/webrtc-aecm -I$(AB)/include \
           -I$(WUPS_ROOT)/include -I$(WUT_ROOT)/include -I$(WUT_ROOT)/usr/include -I$(WUMS_ROOT)/include -I$(PORTLIBS_WIIU)/include -I$(PORTLIBS_PPC)/include
# Resident size matters more than speed here (the .wps sits in console RAM in EVERY title, Wii U Menu included): -Os for everything
# except the hot DSP loops (Opus, echo canceller), which stay -O2. Override with `make OPT=-O2` to compare.
OPT      ?= -Os
HOTOPT   ?= -O2
CFLAGS   := -g -Wall $(OPT) -ffunction-sections -fdata-sections $(MACHDEP) $(INCLUDE) $(DEFS)
CXXFLAGS := $(CFLAGS) -std=c++20
DAVE_FLAGS := -w -fexceptions -frtti -DWITH_MBEDTLS -DDCU_WIIU_ENTROPY -I$(V)/libdave/includes -I$(V)/libdave/src -I$(V)/mlspp/include -I$(V)/mlspp/gen -I$(V)/mlspp/hpke_src
OPUS_FLAGS := -w $(HOTOPT) -DHAVE_CONFIG_H -I$(V)/opus -I$(V)/opus/include -I$(V)/opus/celt -I$(V)/opus/silk -I$(V)/opus/silk/fixed -I$(V)/opus/src
AECM_FLAGS := -w $(HOTOPT) -I$(V)/webrtc-aecm
LDFLAGS  := -g $(MACHDEP) $(RPXSPECS) $(WUPSSPECS) -Wl,-Map,$(BUILD)/$(TARGET).map -Wl,--gc-sections
LIBDIRS  := -L$(PORTLIBS_WIIU)/lib -L$(PORTLIBS_PPC)/lib -L$(AB)/sdk -L$(WUPS_ROOT)/lib -L$(WUT_ROOT)/lib -L$(WUT_ROOT)/usr/lib -L$(WUMS_ROOT)/lib
# libmocha (installs into $(WUT_ROOT)/usr): reads the console's OTP, the key to DiiscordU's saved login (same call DiiscordU makes). zlib: portlibs.
LIBS     := -laudiobridge -lmocha -lnotifications -lz -lwups -lwut

all: $(TARGET).wps
test:
	bash ../tests/host/run_tests.sh
$(BUILD):
	@mkdir -p $@
define rule
$(call OBJ,$(1)): $(1) | $(BUILD)
	$(2) $(3) -c $$< -o $$@
endef
HOTFILES := $(addprefix $(DCU)/voice/,engine.cpp echo_canceller.cpp rate_converter.cpp rtp.cpp)
$(foreach f,$(filter-out $(HOTFILES),$(PLUGIN_SRC) $(DCU_CPP)),$(eval $(call rule,$(f),$(CXX),$(CXXFLAGS))))
$(foreach f,$(HOTFILES),$(eval $(call rule,$(f),$(CXX),$(CXXFLAGS) $(HOTOPT))))
# The per-frame audio path (resampler, echo canceller glue, engine, RTP) is speed-critical: -O2 even though everything else is -Os.
$(foreach f,$(DAVE_CPP),$(eval $(call rule,$(f),$(CXX),$(CXXFLAGS) $(DAVE_FLAGS))))
$(foreach f,$(AECM_CPP),$(eval $(call rule,$(f),$(CXX),$(CXXFLAGS) $(AECM_FLAGS))))
$(foreach f,$(MBEDTLS_C),$(eval $(call rule,$(f),$(CC),$(CFLAGS))))
$(foreach f,$(OPUS_C),$(eval $(call rule,$(f),$(CC),$(CFLAGS) $(OPUS_FLAGS))))
$(foreach f,$(AECM_C),$(eval $(call rule,$(f),$(CC),$(CFLAGS) $(AECM_FLAGS))))
$(TARGET).elf: $(OBJS) ../audiobridge/sdk/libaudiobridge.a
	$(CXX) $(OBJS) $(LDFLAGS) $(LIBDIRS) $(LIBS) -o $@
../audiobridge/sdk/libaudiobridge.a:
	$(MAKE) -C ../audiobridge/sdk
clean:
	rm -rf $(BUILD) $(TARGET).wps $(TARGET).elf
.PHONY: all clean test
