// dv_audio_bridge.h -- DiiscordU's voice engine on top of AudioBridge instead of mic.rpl + SDL.
//
// DiiscordU's VoiceClient talks to the hardware through one small interface, voice::AudioDevice (voice/audio_device.h): start()
// is told which Engine to serve, then something must (a) write microphone samples into engine.micRing() after telling it the
// mic's real rate, and (b) keep calling engine.pullPlayback() and play what comes out. In the app that is platform/audio_wiiu.cpp
// (mic.rpl + SDL2). In a game's process neither is available to a plugin (the game owns AX and the mic), which is exactly what
// the AudioBridge module is for. This class is that interface implemented with libaudiobridge:
//
//   microphone : AB_Mic_Open / AB_Mic_Read   (opened only for the call, closed with it: AudioBridge's on-demand rule)
//   speakers   : one AB_STREAM_VOICE stream, 48 kHz stereo; the module ducks Ufin-BGM-style music streams while it is active
//
// One thread does both jobs every 5 ms. Details that matter (each is covered by tests/host/test_audio_bridge.cpp):
//   * The mic rate. AudioBridge reports it but marks it `rate_verified = 0` until confirmed on hardware, so unless it says it is
//     verified the rate is MEASURED over 1.2 s (as DiiscordU does with mic.rpl) and snapped to 8/16/32/48 kHz. The audio
//     of that first second is dropped, not mis-pitched.
//   * Silence is not submitted. AudioBridge treats a voice stream as "active" (and ducks music) whenever it renders frames, even
//     zeros; Engine::pullPlayback() zero-fills gaps. All-zero chunks are skipped, so music only ducks while somebody is heard.
//   * Latency: at most kQueueChunks x 20 ms are queued inside AudioBridge; the rest waits in the Engine's own ring, which owns the
//     jitter/cushion logic.
//   * Mic busy (the game owns it): the call runs listen-only; micWorking() says so.
#pragma once

#include <atomic>
#include <cstdint>

#include "voice/audio_device.h"   // from DiiscordU
#include "util/thread.h"          // from DiiscordU

#include <audiobridge/audiobridge.h>

namespace dv {

struct AudioOptions {
    uint32_t route = AB_ROUTE_BOTH;   // AB_ROUTE_TV / GAMEPAD / BOTH
    float volume = 1.0f;
};

class AbAudioDevice : public voice::AudioDevice {
public:
    explicit AbAudioDevice(const AudioOptions& o = AudioOptions()) : opt_(o) {}
    ~AbAudioDevice() override { stop(); }

    bool start(voice::Engine& engine) override;
    void stop() override;
    bool micWorking() const override { return micOk_; }
    bool speakerWorking() const override { return spkOk_; }

    void setRoute(uint32_t route);      // any thread, while running
    void setVolume(float v);

    // For the log / the menu.
    uint32_t micRate() const { return micRate_.load(); }
    uint32_t submittedChunks() const { return submitted_.load(); }
    uint32_t skippedSilent() const { return skipped_.load(); }

    static constexpr int kChunkFrames = 960;     // 20 ms: one Engine tick
    static constexpr int kQueueChunks = 3;       // AudioBridge keeps about 60 ms queued
    static constexpr int kCalibrateMs = 1200;

private:
    static void entry(void* self) { static_cast<AbAudioDevice*>(self)->loop(); }
    void loop();
    void pumpMic(int64_t now);
    void pumpSpeaker();

    AudioOptions opt_;
    voice::Engine* engine_ = nullptr;
    AB_Stream stream_ = 0;
    AB_MicSub mic_ = 0;
    bool micOk_ = false, spkOk_ = false;
    std::atomic<bool> run_{false};
    util::Thread thread_;
    // mic calibration (thread only)
    bool calibrated_ = false, rateVerified_ = false;
    int64_t t0_ = 0;
    uint64_t calSamples_ = 0;
    std::atomic<uint32_t> micRate_{0};
    std::atomic<uint32_t> submitted_{0}, skipped_{0};
};

// The rate to use for a measured one: the nominal 8/16/32/48 kHz when within 15 %, else the measurement (pure: tested).
double snapMicRate(double measuredHz);

} // namespace dv
