#include "dv_audio_bridge.h"

#include <cstring>

#include "dv_log.h"
#include "net/net_time.h"
#include "voice/engine.h"

namespace dv {

double snapMicRate(double measured) {
    static const double known[] = {8000, 16000, 32000, 48000};
    for (double k : known) if (measured > k * 0.85 && measured < k * 1.15) return k;
    return measured;
}

bool AbAudioDevice::start(voice::Engine& engine) {
    engine_ = &engine;
    if (!AB_IsAvailable()) { DV_LOG("audio: AudioBridge is not available"); return false; }

    AB_StreamConfig cfg;
    AB_StreamConfig_Default(&cfg);
    cfg.sample_rate = 48000;
    cfg.channels = 2;
    cfg.kind = AB_STREAM_VOICE;
    cfg.buffer_ms = 100;            // the ring rounds up to a power of two frames: 4800 -> 8192 = 32 KB (was 200 ms = 64 KB). We queue <= 60 ms.
    cfg.prebuffer_ms = 20;          // short: silent chunks are not submitted, so every burst of speech pre-buffers again
    cfg.route = opt_.route;
    cfg.volume = opt_.volume;
    const AB_Result sr = AB_Audio_CreateStream(&cfg, &stream_);
    spkOk_ = AB_Succeeded(sr);
    if (!spkOk_) { stream_ = 0; DV_LOG("audio: no speaker stream: %s", AB_ResultToString(sr)); }

    AB_MicConfig mc;
    std::memset(&mc, 0, sizeof(mc));
    mc.struct_size = sizeof(mc);
    mc.buffer_ms = 100;             // the pump polls every 5 ms. Also the most mic audio that can pile up in the module when the pump is late (was 500 ms of lag)
    const AB_Result mr = AB_Mic_Open(&mc, &mic_);
    micOk_ = AB_Succeeded(mr);
    if (!micOk_) { mic_ = 0; DV_LOG("audio: microphone not available (%s): listen-only", AB_ResultToString(mr)); }

    calibrated_ = false;
    rateVerified_ = false;
    calSamples_ = 0;
    micRate_ = 0;
    if (micOk_) {
        AB_MicInfo mi;
        std::memset(&mi, 0, sizeof(mi));
        mi.struct_size = sizeof(mi);
        if (AB_Succeeded(AB_Mic_GetInfo(mic_, &mi)) && mi.rate_verified && mi.sample_rate >= 8000) {
            rateVerified_ = calibrated_ = true;
            micRate_ = mi.sample_rate;
            engine.setMicRate((double)mi.sample_rate);
            DV_LOG("audio: mic rate %u Hz (verified by AudioBridge)", (unsigned)mi.sample_rate);
        }
    }
    // The echo canceller's delay hint: what AudioBridge queues + its refill granularity + the mic's polling.
    engine.setDeviceLatencyMs(kQueueChunks * 20 + 40 + 40);

    if (!micOk_ && !spkOk_) return false;
    run_ = true;
    if (!thread_.start(&AbAudioDevice::entry, this, 24 * 1024, 14)) {
        run_ = false;
        stop();
        return false;
    }
    return true;
}

void AbAudioDevice::stop() {
    run_ = false;
    thread_.join();
    if (mic_) { AB_Mic_Close(mic_); mic_ = 0; }
    if (stream_) { AB_Audio_DestroyStream(stream_); stream_ = 0; }
    micOk_ = spkOk_ = false;
}

void AbAudioDevice::setRoute(uint32_t route) { opt_.route = route; if (stream_) AB_Audio_SetRoute(stream_, route); }
void AbAudioDevice::setVolume(float v) { opt_.volume = v; if (stream_) AB_Audio_SetVolume(stream_, v); }

void AbAudioDevice::loop() {
    t0_ = nettime::nowMs();
    while (run_) {
        pumpMic(nettime::nowMs());
        pumpSpeaker();
        nettime::sleepMs(5);
    }
}

void AbAudioDevice::pumpMic(int64_t now) {
    if (!micOk_) return;
    int16_t chunk[512];
    for (int rounds = 0; rounds < 8; rounds++) {
        uint32_t got = 0;
        if (!AB_Succeeded(AB_Mic_Read(mic_, chunk, 512, &got)) || got == 0) break;
        if (!calibrated_) calSamples_ += got;                         // dropped until the rate is known, not mis-pitched
        else if (engine_->active()) engine_->micRing().write(chunk, got);   // lean engine: the ring only exists during a call
        if (got < 512) break;
    }
    if (!calibrated_ && now - t0_ >= kCalibrateMs) {
        const double measured = (double)calSamples_ * 1000.0 / (double)(now - t0_);
        const double rate = snapMicRate(measured);
        DV_LOG("audio: mic rate measured %.0f Hz, using %.0f Hz", measured, rate);
        micRate_ = (uint32_t)rate;
        engine_->setMicRate(rate);
        calibrated_ = true;
    }
}

void AbAudioDevice::pumpSpeaker() {
    if (!spkOk_) return;
    AB_StreamInfo si;
    std::memset(&si, 0, sizeof(si));
    si.struct_size = sizeof(si);
    if (!AB_Succeeded(AB_Audio_GetInfo(stream_, &si))) return;
    uint32_t queued = si.queued_frames;
    int16_t pcm[kChunkFrames * 2];
    for (int i = 0; i < 4 && queued < (uint32_t)kChunkFrames * kQueueChunks; i++) {
        engine_->pullPlayback(pcm, kChunkFrames);     // always fills the whole chunk, zeros where nobody is heard
        bool silent = true;
        for (int k = 0; k < kChunkFrames * 2; k++) if (pcm[k] != 0) { silent = false; break; }
        if (silent) { skipped_++; break; }            // nothing to play: do not make the module duck the music for zeros
        uint32_t took = 0;
        AB_Audio_Submit(stream_, pcm, kChunkFrames, &took);
        submitted_++;
        queued += took;
        if (took < (uint32_t)kChunkFrames) break;     // the ring is full: try again next tick (this chunk's tail is dropped)
    }
}

} // namespace dv
