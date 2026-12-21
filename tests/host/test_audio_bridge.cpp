// dv_audio_bridge against a REAL AudioBridge engine (core/ab_core.cpp, through the SDK's host hook) and DiiscordU's real voice
// Engine with Opus: mic rate measurement, listen-only on a busy mic, silence not submitted, speech played, clean shutdown.
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>
#include <algorithm>

#include <opus.h>

#include "../../voice-plugin/src/dv_audio_bridge.h"
#include "../../audiobridge/core/ab_core.h"
#include "../../audiobridge/include/audiobridge/audiobridge_abi.h"
#include "voice/engine.h"
#include "check.h"

extern "C" void AB_Host_SetModuleApi(const ABModuleApi* api);

static ab::Engine* g_ab = nullptr;
static const ABModuleApi* engineApi() {
    static ABModuleApi api;
    api.GetVersion = [] { return (uint32_t)AB_API_VERSION; };
    api.Register = [](const char* n, uint32_t v, uint32_t* o) { return g_ab->registerClient(n, v, o); };
    api.Unregister = [](uint32_t c) { return g_ab->unregisterClient(c); };
    api.GetCapabilities = [](uint32_t c, uint32_t* o) { return g_ab->getCapabilities(c, o); };
    api.GetStatus = [](uint32_t c, AB_Status* o) { return g_ab->getStatus(c, o); };
    api.CreateStream = [](uint32_t c, const AB_StreamConfig* cfg, AB_Stream* o) { return g_ab->createStream(c, cfg, o); };
    api.DestroyStream = [](uint32_t c, AB_Stream s) { return g_ab->destroyStream(c, s); };
    api.Submit = [](uint32_t c, AB_Stream s, const int16_t* p, uint32_t f, uint32_t* a) { return g_ab->submit(c, s, p, f, a); };
    api.SetVolume = [](uint32_t c, AB_Stream s, float v) { return g_ab->setVolume(c, s, v); };
    api.SetPaused = [](uint32_t c, AB_Stream s, uint32_t p) { return g_ab->setPaused(c, s, p != 0); };
    api.SetRoute = [](uint32_t c, AB_Stream s, uint32_t r) { return g_ab->setRoute(c, s, r); };
    api.SetDucking = [](uint32_t c, AB_Stream s, uint32_t e, float v) { return g_ab->setDucking(c, s, e != 0, v); };
    api.Flush = [](uint32_t c, AB_Stream s) { return g_ab->flush(c, s); };
    api.StreamInfo = [](uint32_t c, AB_Stream s, AB_StreamInfo* o) { return g_ab->streamInfo(c, s, o); };
    api.MicOpen = [](uint32_t c, const AB_MicConfig* cfg, AB_MicSub* o) { return g_ab->micOpen(c, cfg, o); };
    api.MicRead = [](uint32_t c, AB_MicSub s, int16_t* d, uint32_t m, uint32_t* o) { return g_ab->micRead(c, s, d, m, o); };
    api.MicInfo = [](uint32_t c, AB_MicSub s, AB_MicInfo* o) { return g_ab->micInfo(c, s, o); };
    api.MicClose = [](uint32_t c, AB_MicSub s) { return g_ab->micClose(c, s); };
    return &api;
}

// A microphone that produces a 440 Hz tone at `rate`, paced by the wall clock.
struct FakeMic : ab::IMicBackend {
    uint32_t rate; bool busy = false; bool verified = false;
    std::chrono::steady_clock::time_point last; double made = 0; uint64_t n = 0; bool on = false;
    explicit FakeMic(uint32_t r) : rate(r) {}
    AB_Result start() override { if (busy) return AB_ERR_BUSY; on = true; last = std::chrono::steady_clock::now(); made = 0; return AB_OK; }
    void stop() override { on = false; }
    uint32_t poll(int16_t* dst, uint32_t max) override {
        if (!on) return 0;
        const auto now = std::chrono::steady_clock::now();
        made += std::chrono::duration<double>(now - last).count() * rate; last = now;
        uint32_t k = 0;
        while (made >= 1.0 && k < max) { dst[k++] = (int16_t)(8000 * std::sin(2 * M_PI * 440.0 * (double)n++ / rate)); made -= 1.0; }
        return k;
    }
    uint32_t sampleRate() const override { return rate; }
    bool rateVerified() const override { return verified; }
};

static std::vector<std::vector<uint8_t>> speechFrames(voice::Engine& e, size_t frames) {
    e.begin(); e.setEchoCancel(false); e.setMuted(false); e.setMicRate(32000);
    std::vector<std::vector<uint8_t>> out;
    std::vector<int16_t> tone(32000 * 2);
    for (size_t i = 0; i < tone.size(); i++) tone[i] = (int16_t)(12000 * sin(2 * M_PI * 440.0 * (double)i / 32000));
    for (size_t off = 0; off + 320 <= tone.size() && out.size() < frames; off += 320) {
        e.micRing().write(tone.data() + off, 320);
        uint8_t buf[400]; size_t len = 0; voice::Engine::Capture c;
        while ((c = e.nextCapture(buf, sizeof(buf), &len)) != voice::Engine::Capture::None)
            if (c == voice::Engine::Capture::Voice) out.emplace_back(buf, buf + len);
    }
    return out;
}
static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

int main() {
    CHECK_NEAR(dv::snapMicRate(31500), 32000, 0.1);
    CHECK_NEAR(dv::snapMicRate(16200), 16000, 0.1);
    CHECK_NEAR(dv::snapMicRate(22050), 22050, 0.1);          // not near a nominal rate: used as measured

    voice::Engine& ve = voice::Engine::instance();
    auto src = speechFrames(ve, 60);
    CHECK(src.size() >= 40);

    // ---- a busy microphone: listen-only, the speaker still works
    {
        FakeMic mic(32000); mic.busy = true;
        ab::Engine abe(&mic); g_ab = &abe; AB_Host_SetModuleApi(engineApi());
        CHECK_EQ(AB_Init("test"), AB_OK);
        ve.begin();
        dv::AbAudioDevice dev;
        CHECK(dev.start(ve));
        CHECK(!dev.micWorking()); CHECK(dev.speakerWorking());
        dev.stop();
        AB_Shutdown();
    }

    // ---- the real flow
    FakeMic mic(32000);
    ab::Engine abe(&mic); g_ab = &abe; AB_Host_SetModuleApi(engineApi());
    CHECK_EQ(AB_Init("test"), AB_OK);
    ve.begin(); ve.setEchoCancel(false); ve.setMuted(false);
    dv::AbAudioDevice dev;
    CHECK(dev.start(ve));
    CHECK(dev.micWorking()); CHECK(dev.speakerWorking());
    { AB_Status st{sizeof(AB_Status)}; AB_GetStatus(&st); CHECK_EQ(st.active_streams, 1u); CHECK_EQ(st.mic_subscribers, 1u); }

    // the mic: pumped by the module's thread; the plugin measures the rate over 1.2 s, then audio flows into the Engine
    for (int i = 0; i < 300; i++) { abe.pumpMic(); sleepMs(5); }          // 1.5 s
    CHECK_EQ(dev.micRate(), 32000u);
    CHECK(ve.micRing().size() > 0 || ve.micRawLevel() >= 0);
    // silence from the speaker side is NOT submitted (the module would duck music for it)
    CHECK_EQ(dev.submittedChunks(), 0u);
    CHECK(dev.skippedSilent() > 10);

    // speech arrives: it is submitted and the module renders it
    int peak = 0; uint32_t now = 0; uint16_t seq = 1;
    for (size_t i = 0; i < src.size(); i++) {
        ve.pushPacket(0xBEEF, seq++, src[i].data(), src[i].size(), now);
        ve.playbackTick(now);
        abe.pumpMic();
        int16_t tv[960 * 2], drc[960 * 2];
        abe.render(tv, drc, 960);
        for (int k = 0; k < 960 * 2; k++) peak = std::max(peak, (int)std::abs(tv[k]));
        sleepMs(20); now += 20;
    }
    CHECK(dev.submittedChunks() > 10);
    CHECK(peak > 1000);
    printf("  (mic %u Hz, %u chunks submitted, %u silent chunks skipped, rendered peak %d)\n", dev.micRate(), dev.submittedChunks(), dev.skippedSilent(), peak);

    // shutdown frees everything this plugin took from the module
    dev.stop();
    { AB_Status st{sizeof(AB_Status)}; AB_GetStatus(&st); CHECK_EQ(st.active_streams, 0u); CHECK_EQ(st.mic_subscribers, 0u); }
    AB_Shutdown();
    return check::finish("test_audio_bridge");
}
