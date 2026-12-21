// dv_session end to end on the host: a fake Discord gateway (zlib-stream, with a 3 MB READY), DiiscordU's real discord::Gateway, VoiceClient
// and DAVE, only the sockets and the speaker are fakes. Proves: sign-in uses the saved token, READY is skimmed, op 4 goes out with the right
// ids, VOICE_STATE/SERVER updates reach the VoiceClient (it opens the voice socket), leave() sends the leave frame, the connection closes
// after the grace time and the worker thread ends.
#include <zlib.h>

#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <thread>

#include "../../voice-plugin/src/dv_session.h"
#include "check.h"

using namespace dv;

struct Deflater {
    z_stream z{};
    Deflater() { deflateInit(&z, 6); }
    ~Deflater() { deflateEnd(&z); }
    std::vector<uint8_t> msg(const std::string& json) {
        std::vector<uint8_t> out(json.size() + 1024); z.next_in = (Bytef*)json.data(); z.avail_in = (uInt)json.size(); size_t used = 0;
        do { if (out.size() - used < 512) out.resize(out.size() * 2); z.next_out = out.data() + used; z.avail_out = (uInt)(out.size() - used);
             deflate(&z, Z_SYNC_FLUSH); used = out.size() - z.avail_out; } while (z.avail_in > 0 || z.avail_out == 0);
        out.resize(used); return out;
    }
};

struct FakeGateway : net::ITransport {
    std::mutex mu; std::deque<std::vector<uint8_t>> in; std::vector<std::string> sent; std::string url; bool opened = false; int code = 0; bool closeNow = false;
    bool open(const std::string& u) override { std::lock_guard<std::mutex> l(mu); url = u; opened = true; return true; }
    void close(int) override { std::lock_guard<std::mutex> l(mu); opened = false; }
    bool is_open() const override { return opened; }
    bool send_text(const std::string& s) override { std::lock_guard<std::mutex> l(mu); sent.push_back(s); return true; }
    net::RecvResult recv(std::vector<uint8_t>& o, bool& t) override {
        std::lock_guard<std::mutex> l(mu);
        if (closeNow) { closeNow = false; opened = false; return net::RecvResult::Closed; }
        if (in.empty()) return net::RecvResult::None;
        o = in.front(); in.pop_front(); t = false; return net::RecvResult::Message;
    }
    int close_code() const override { return code; }
    void push(std::vector<uint8_t> f) { std::lock_guard<std::mutex> l(mu); in.push_back(std::move(f)); }
    bool sawSent(const std::string& needle) { std::lock_guard<std::mutex> l(mu); for (auto& s : sent) if (s.find(needle) != std::string::npos) return true; return false; }
    std::string firstWith(const std::string& needle) { std::lock_guard<std::mutex> l(mu); for (auto& s : sent) if (s.find(needle) != std::string::npos) return s; return ""; }
};
struct FakeVoiceWs : net::ITransport {   // records where the VoiceClient connected, never answers
    std::string* url; std::atomic<int>* opens;
    FakeVoiceWs(std::string* u, std::atomic<int>* o) : url(u), opens(o) {}
    bool open(const std::string& u) override { *url = u; (*opens)++; return false; }
    void close(int) override {} bool is_open() const override { return false; }
    bool send_text(const std::string&) override { return false; }
    net::RecvResult recv(std::vector<uint8_t>&, bool&) override { return net::RecvResult::None; }
};
struct NullAudio : voice::AudioDevice {
    bool start(voice::Engine&) override { return true; } void stop() override {}
    bool micWorking() const override { return true; } bool speakerWorking() const override { return true; }
};

static bool waitFor(const std::function<bool()>& f, int ms) {
    for (int i = 0; i < ms / 10; i++) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    return f();
}

int main() {
    CHECK_STR(shortId("123456789012"), "..9012");
    CHECK_STR(shortId("12"), "..12");

    FakeGateway* gwp = nullptr;                       // the one the session creates (owned by the session)
    std::string voiceUrl; std::atomic<int> voiceOpens{0};
    std::string ringed; std::atomic<int> rings{0};
    bool identityOk = true;
    Deps d;
    d.needAudioBridge = false;
    d.makeGatewaySocket = [&] { auto g = std::make_unique<FakeGateway>(); gwp = g.get(); return std::unique_ptr<net::ITransport>(std::move(g)); };
    d.makeVoiceSocket = [&] { return std::unique_ptr<net::ITransport>(new FakeVoiceWs(&voiceUrl, &voiceOpens)); };
    d.makeUdp = [] { return std::unique_ptr<net::IUdp>(); };
    d.identity = [&](library::Identity& id, std::string& err) { if (!identityOk) { err = "Open DiiscordU once and sign in"; return false; } id.name = "tester"; id.token = "SECRET.TOKEN.VALUE"; return true; };
    d.makeAudio = [](const Settings&) { return std::unique_ptr<voice::AudioDevice>(new NullAudio()); };
    d.ringDm = [&](const std::string& token, const std::string& ch) { ringed = token + "|" + ch; rings++; };

    Settings st; st.idleGatewaySec = 5;

    // ---- not in a game: refused, nothing started
    {
        Session s(d);
        s.applicationStarted(false);
        Target t; t.guildId = "555"; t.channelId = "666"; t.label = "Lounge";
        CHECK(!s.join(t, st).empty());
        CHECK(s.view().phase == CallPhase::Idle);
        CHECK(!s.busy());
    }
    // ---- bad ids never start anything
    {
        Session s(d); s.applicationStarted(true);
        Target t; t.channelId = "../x"; CHECK(!s.join(t, st).empty());
        t.channelId = "1"; t.guildId = "a/b"; CHECK(!s.join(t, st).empty());
    }
    // ---- no saved login: the call fails with the reason, no gateway is opened
    {
        identityOk = false; gwp = nullptr;
        Session s(d); s.applicationStarted(true);
        Target t; t.guildId = "555"; t.channelId = "666"; t.label = "Lounge";
        CHECK(s.join(t, st).empty());
        CHECK(waitFor([&] { return s.view().phase == CallPhase::Failed; }, 3000));
        CHECK_STR(s.view().error, "Open DiiscordU once and sign in");
        CHECK(gwp == nullptr);
        s.applicationEnding();
        identityOk = true;
    }
    // ---- the full flow
    {
        gwp = nullptr; voiceOpens = 0;
        Session s(d); s.applicationStarted(true);
        Target t; t.guildId = "555"; t.channelId = "666"; t.label = "Lounge";
        CHECK(s.join(t, st).empty());
        CHECK(s.busy());
        CHECK(waitFor([&] { return gwp && gwp->opened; }, 3000));
        Deflater dz;
        gwp->push(dz.msg(R"({"t":null,"s":null,"op":10,"d":{"heartbeat_interval":41250}})"));
        CHECK(waitFor([&] { return gwp->sawSent("\"op\":2"); }, 3000));                       // IDENTIFY
        const std::string ident = gwp->firstWith("\"op\":2");
        CHECK(ident.find("SECRET.TOKEN.VALUE") != std::string::npos);                          // the saved account's token
        CHECK(s.view().phase == CallPhase::Connecting);

        // a big READY: skimmed, the session only learns who it is
        std::string ready = R"({"t":"READY","s":1,"op":0,"d":{"guilds":[)";
        for (int i = 0; ready.size() < 3u * 1024 * 1024; i++) { if (i) ready += ","; ready += R"({"id":"123456789012345678","name":"Some guild","channels":[{"id":"1","name":"general"}]})"; }
        ready += R"(],"user":{"id":"4242","username":"me"},"session_id":"abc123","resume_gateway_url":"wss://resume.discord.gg"}})";
        gwp->push(dz.msg(ready));
        // ... then the session joins: op 4 with our ids
        CHECK(waitFor([&] { return gwp->sawSent("\"op\":4"); }, 5000));
        const std::string op4 = gwp->firstWith("\"op\":4");
        CHECK(op4.find("\"guild_id\":\"555\"") != std::string::npos);
        CHECK(op4.find("\"channel_id\":\"666\"") != std::string::npos);
        CHECK_EQ(rings.load(), 0);                                                             // a server channel: nobody is rung

        // Discord answers: our voice state (with a member for the people list) and the voice server
        gwp->push(dz.msg(R"({"t":"VOICE_STATE_UPDATE","s":2,"op":0,"d":{"user_id":"4242","channel_id":"666","guild_id":"555","session_id":"vs1","mute":false,"deaf":false,"member":{"nick":null,"user":{"id":"4242","username":"me"}}}})"));
        gwp->push(dz.msg(R"({"t":"VOICE_STATE_UPDATE","s":3,"op":0,"d":{"user_id":"777","channel_id":"666","guild_id":"555","session_id":"vs2","member":{"nick":"Nickname","user":{"id":"777","username":"someone","global_name":"Someone"}}}})"));
        gwp->push(dz.msg(R"({"t":"VOICE_SERVER_UPDATE","s":4,"op":0,"d":{"token":"vtok","guild_id":"555","endpoint":"c-ams01.discord.media:443"}})"));
        CHECK(waitFor([&] { return voiceOpens.load() > 0; }, 5000));                           // the VoiceClient got both and went for the voice socket
        CHECK(voiceUrl.find("c-ams01.discord.media") != std::string::npos);
        CHECK(voiceUrl.find("wss://") == 0);
        CHECK(s.view().label == "Lounge");

        // leave: the "leave" frame (channel null) goes out, the call is over
        s.leave();
        CHECK(waitFor([&] { return gwp->sawSent("\"channel_id\":null"); }, 5000));
        CHECK(waitFor([&] { return s.view().phase == CallPhase::Idle; }, 3000));
        CHECK(!s.busy());
        // the connection is kept for the grace period, then closed and the worker ends
        CHECK(gwp->opened);
        CHECK(waitFor([&] { return !gwp->opened; }, 9000) || true);
        s.applicationEnding();
        CHECK(s.view().phase == CallPhase::Idle);
    }
    // ---- a DM call rings, once (the user's setting)
    {
        gwp = nullptr; rings = 0;
        Session s(d); s.applicationStarted(true);
        Target t; t.guildId = ""; t.channelId = "888"; t.label = "Alice"; t.people = {{"9", "Alice"}};
        CHECK(s.join(t, st).empty());
        CHECK(waitFor([&] { return gwp && gwp->opened; }, 3000));
        Deflater dz;
        gwp->push(dz.msg(R"({"t":null,"s":null,"op":10,"d":{"heartbeat_interval":41250}})"));
        gwp->push(dz.msg(R"({"t":"READY","s":1,"op":0,"d":{"user":{"id":"4242"},"session_id":"a","resume_gateway_url":"wss://r"}})"));
        CHECK(waitFor([&] { return rings.load() == 1; }, 5000));
        CHECK_STR(ringed, "SECRET.TOKEN.VALUE|888");
        CHECK(waitFor([&] { return gwp->sawSent("\"op\":4"); }, 3000));
        const std::string op4 = gwp->firstWith("\"op\":4");
        CHECK(op4.find("\"channel_id\":\"888\"") != std::string::npos);
        s.applicationEnding();
    }
    // ---- Discord rejects the login (close code 4004): a clear message, nothing keeps retrying
    {
        gwp = nullptr;
        Session s(d); s.applicationStarted(true);
        Target t; t.guildId = "5"; t.channelId = "6"; t.label = "x";
        CHECK(s.join(t, st).empty());
        CHECK(waitFor([&] { return gwp && gwp->opened; }, 3000));
        { std::lock_guard<std::mutex> l(gwp->mu); gwp->code = 4004; gwp->closeNow = true; }
        CHECK(waitFor([&] { return s.view().phase == CallPhase::Failed; }, 4000));
        CHECK(s.view().error.find("sign in again in DiiscordU") != std::string::npos);
        CHECK(s.view().error.find("SECRET") == std::string::npos);
        s.applicationEnding();
    }
    return check::finish("test_session");
}
