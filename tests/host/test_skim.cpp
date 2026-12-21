// Host tests for dv_skim: the streaming scanner, the zlib-stream front end, and the real discord::Gateway fed through it.
#include <zlib.h>

#include <deque>
#include <string>
#include <vector>

#include "../../voice-plugin/src/dv_skim.h"
#include "discord/gateway.h"
#include "check.h"

using namespace dv::skim;

// Discord's side of a zlib-stream: one deflate context for the whole connection, a sync flush after each message.
struct Deflater {
    z_stream z{};
    Deflater() { deflateInit(&z, 6); }
    ~Deflater() { deflateEnd(&z); }
    std::vector<uint8_t> msg(const std::string& json) {
        std::vector<uint8_t> out(json.size() + 1024);
        z.next_in = (Bytef*)json.data(); z.avail_in = (uInt)json.size();
        size_t used = 0;
        do {
            if (out.size() - used < 512) out.resize(out.size() * 2);
            z.next_out = out.data() + used; z.avail_out = (uInt)(out.size() - used);
            deflate(&z, Z_SYNC_FLUSH);
            used = out.size() - z.avail_out;
        } while (z.avail_in > 0 || z.avail_out == 0);
        out.resize(used);
        return out;
    }
};

struct FakeWs : net::ITransport {
    std::deque<std::vector<uint8_t>> in;
    std::vector<std::string> sent;
    bool opened = false;
    bool open(const std::string&) override { opened = true; return true; }
    void close(int) override { opened = false; }
    bool is_open() const override { return opened; }
    bool send_text(const std::string& s) override { sent.push_back(s); return true; }
    net::RecvResult recv(std::vector<uint8_t>& out, bool& isText) override {
        if (in.empty()) return net::RecvResult::None;
        out = in.front(); in.pop_front(); isText = false; return net::RecvResult::Message;
    }
};

static Message scan(const std::string& s, size_t chunk = 0) {
    JsonScanner sc(64);
    if (!chunk) sc.feed(s.data(), s.size());
    else for (size_t i = 0; i < s.size(); i += chunk) sc.feed(s.data() + i, std::min(chunk, s.size() - i));
    Message m; sc.finish(m); return m;
}

int main() {
    // ---- scanner: member order, nesting, escapes, chunking
    for (size_t chunk : {(size_t)0, (size_t)1, (size_t)3, (size_t)7}) {
        Message m = scan(R"({"t":"READY","s":1,"op":0,"d":{"v":10,"user":{"id":"123","username":"x\"y","guilds":[1,2]},"guilds":[{"id":"9","name":"a\\b\u00e9","user":{"id":"WRONG"}}],"session_id":"sess\/1","resume_gateway_url":"wss://r.discord.gg"}})", chunk);
        CHECK(m.ok); CHECK_EQ(m.op, 0); CHECK(m.hasSeq); CHECK_EQ(m.seq, 1LL);
        CHECK_STR(m.type, "READY"); CHECK_STR(m.userId, "123"); CHECK_STR(m.sessionId, "sess/1");
        CHECK_STR(m.resumeUrl, "wss://r.discord.gg");
        CHECK(m.dTooBig);                                              // bigger than the 64-byte cap here
    }
    {   // any member order, null t and s, primitive d
        Message m = scan(R"({"d":null,"op":11,"s":null,"t":null})");
        CHECK(m.ok); CHECK_EQ(m.op, 11); CHECK(!m.hasSeq); CHECK(m.type.empty()); CHECK_STR(m.d, "null");
        Message h = scan(R"({"t":null,"s":null,"op":10,"d":{"heartbeat_interval":41250,"_trace":["a,b"]}})");
        CHECK(h.ok); CHECK_EQ(h.op, 10); CHECK_STR(h.d, R"({"heartbeat_interval":41250,"_trace":["a,b"]})");
        Message v = scan(R"({"t":"VOICE_STATE_UPDATE","s":42,"op":0,"d":{"user_id":"1","channel_id":"2","a":"x, y}"} })");
        CHECK(v.ok); CHECK_EQ(v.seq, 42LL); CHECK_STR(v.d, R"({"user_id":"1","channel_id":"2","a":"x, y}"})");
    }
    {   // malformed / cut off
        CHECK(!scan(R"({"op":0,"d":{"a":[1,2)").ok);
        CHECK(!scan("").ok);
        CHECK(!scan(R"({"op":0,"d":"unterminated)").ok);
    }
    {   // a READY wrongly shaped never crashes
        Message m = scan(R"({"t":"READY","s":2,"op":0,"d":[{"session_id":"nope"}]})");
        CHECK(m.ok); CHECK(m.sessionId.empty());
    }

    // ---- synthesize
    {
        Message r; r.ok = true; r.op = 0; r.hasSeq = true; r.seq = 7; r.type = "READY"; r.sessionId = "s\"q"; r.resumeUrl = "wss://x"; r.userId = "5";
        const std::string s = synthesize(r);
        discord::Gateway* dummy = nullptr; (void)dummy;
        CHECK_STR(s, R"({"op":0,"s":7,"t":"READY","d":{"session_id":"s\"q","resume_gateway_url":"wss://x","user":{"id":"5"}}})");
        Message p; p.ok = true; p.op = 0; p.hasSeq = true; p.seq = 8; p.type = "PRESENCE_UPDATE"; p.d = R"({"big":1})";
        CHECK_STR(synthesize(p), R"({"op":0,"s":8,"t":"PRESENCE_UPDATE","d":null})");
        p.type = "VOICE_SERVER_UPDATE";
        CHECK_STR(synthesize(p), R"({"op":0,"s":8,"t":"VOICE_SERVER_UPDATE","d":{"big":1}})");
    }

    // ---- zlib-stream: several messages on one context, frames split anywhere, a HUGE READY
    {
        Deflater dz;
        FakeWs ws; SkimTransport t(ws);
        t.open("wss://x");
        std::string huge = R"({"t":"READY","s":1,"op":0,"d":{"guilds":[)";
        const std::string guild = R"({"id":"123456789012345678","name":"Some guild with a name","channels":[{"id":"1","name":"general","permission_overwrites":[{"id":"2","allow":"1","deny":"2"}]}],"members":[{"user":{"id":"77","username":"someone"}}]})";
        size_t n = 0;
        while (huge.size() < 24u * 1024 * 1024) { if (n++) huge += ","; huge += guild; }
        huge += R"(],"user":{"id":"4242","username":"me"},"session_id":"abc123","resume_gateway_url":"wss://resume.discord.gg"}})";
        auto hello = dz.msg(R"({"t":null,"s":null,"op":10,"d":{"heartbeat_interval":41250}})");
        auto ready = dz.msg(huge);
        auto pres = dz.msg(R"({"t":"PRESENCE_UPDATE","s":2,"op":0,"d":{"user":{"id":"9"},"status":"online"}})");
        auto vsu = dz.msg(R"({"t":"VOICE_STATE_UPDATE","s":3,"op":0,"d":{"user_id":"4242","channel_id":"55","session_id":"vs1","mute":false}})");
        ws.in.push_back(hello);
        // the READY arrives as three WebSocket frames (split at awkward places)
        const size_t a = ready.size() / 3, b = 2 * ready.size() / 3 + 1;
        ws.in.push_back(std::vector<uint8_t>(ready.begin(), ready.begin() + a));
        ws.in.push_back(std::vector<uint8_t>(ready.begin() + a, ready.begin() + b));
        ws.in.push_back(std::vector<uint8_t>(ready.begin() + b, ready.end()));
        ws.in.push_back(pres);
        ws.in.push_back(vsu);

        std::vector<std::string> got;
        for (int i = 0; i < 10; i++) {
            std::vector<uint8_t> o; bool text = false;
            if (t.recv(o, text) != net::RecvResult::Message) break;
            CHECK(text);
            got.emplace_back(o.begin(), o.end());
        }
        CHECK_EQ(got.size(), (size_t)4);
        CHECK_STR(got[0], R"({"op":10,"d":{"heartbeat_interval":41250}})");
        CHECK_STR(got[1], R"({"op":0,"s":1,"t":"READY","d":{"session_id":"abc123","resume_gateway_url":"wss://resume.discord.gg","user":{"id":"4242"}}})");
        CHECK_STR(got[2], R"({"op":0,"s":2,"t":"PRESENCE_UPDATE","d":null})");
        CHECK_STR(got[3], R"({"op":0,"s":3,"t":"VOICE_STATE_UPDATE","d":{"user_id":"4242","channel_id":"55","session_id":"vs1","mute":false}})");
        CHECK(t.stats().biggest > 20u * 1024 * 1024);        // it really was a huge message ...
        CHECK(got[1].size() < 200);                          // ... and the Gateway only ever sees a tiny one
        CHECK_EQ(t.stats().reduced, 1u);
        printf("  (a %.1f MB READY became %zu bytes; compressed it was %zu KB)\n", t.stats().biggest / 1048576.0, got[1].size(), ready.size() / 1024);
    }

    // ---- the real discord::Gateway on top: seq, heartbeats, READY and dispatches
    {
        Deflater dz;
        FakeWs ws; SkimTransport t(ws);
        std::vector<std::string> events;
        std::string sessionSeen;
        discord::GatewayCallbacks cb;
        cb.on_dispatch = [&](const std::string& ev, djson::View d) {
            events.push_back(ev);
            if (ev == "READY") sessionSeen = d["user"].str("id");
        };
        discord::Gateway gw(t, cb);
        discord::GatewayConfig cfg; cfg.token = "tok";
        gw.connect(cfg);
        ws.in.push_back(dz.msg(R"({"t":null,"s":null,"op":10,"d":{"heartbeat_interval":41250}})"));
        gw.tick(1000);
        gw.tick(1010);
        ws.in.push_back(dz.msg(R"({"t":"READY","s":1,"op":0,"d":{"user":{"id":"77"},"session_id":"s","resume_gateway_url":"wss://r","guilds":[{"id":"1"}]}})"));
        ws.in.push_back(dz.msg(R"({"t":"MESSAGE_CREATE","s":2,"op":0,"d":{"content":"hi"}})"));
        ws.in.push_back(dz.msg(R"({"t":"VOICE_SERVER_UPDATE","s":3,"op":0,"d":{"token":"vt","guild_id":"5","endpoint":"e.discord.media:443"}})"));
        gw.tick(1020);
        CHECK(gw.state() == discord::GatewayState::Ready);
        CHECK_STR(sessionSeen, "77");
        CHECK_EQ(events.size(), (size_t)3);
        CHECK_STR(events[0], "READY"); CHECK_STR(events[1], "MESSAGE_CREATE"); CHECK_STR(events[2], "VOICE_SERVER_UPDATE");
        ws.sent.clear();
        gw.tick(1000 + 41250 + 5000);                        // heartbeat time: it must carry the LAST sequence number, 3
        bool hb = false;
        for (const std::string& s : ws.sent) if (s.find("\"op\":1") != std::string::npos && s.find("\"d\":3") != std::string::npos) hb = true;
        CHECK(hb);
        bool identified = false;
        (void)identified;
    }
    {   // notifications: MESSAGE_CREATE / CALL_CREATE fields reach the event handler; look-alike keys deeper down do not
        FakeWs ws; SkimTransport t(ws); Deflater df;
        std::vector<Message> got;
        t.setEventHandler([&](const Message& m) { got.push_back(m); });
        ws.in.push_back(df.msg(R"({"t":"MESSAGE_CREATE","s":5,"op":0,"d":{"id":"1","type":0,"content":"hello \"world\" caf\u00e9 \u00e9","channel_id":"222","author":{"id":"333","username":"bob","global_name":"Bobby","member":{"id":"BAD"}},"attachments":[{"id":"9","content":"NO"}],"mentions":[{"username":"zed","id":"111","member":{"id":"NO","username":"NOPE"},"global_name":"Zed Z"},{"id":"444","username":"plain","global_name":null}],"mention_everyone":true,"embeds":[{"author":{"id":"NO","username":"NO"},"content":"NO"}],"referenced_message":{"content":"NO","channel_id":"NO","author":{"id":"NO"}},"guild_id":"555"}})"));
        ws.in.push_back(df.msg(R"({"t":"CALL_CREATE","s":6,"op":0,"d":{"channel_id":"777","message_id":"1","ringing":["111","222"],"voice_states":[{"user_id":"1","channel_id":"NO"}]}})"));
        ws.in.push_back(df.msg(R"({"t":"MESSAGE_CREATE","s":7,"op":0,"d":{"type":19,"content":"","channel_id":"8","author":{"id":"9","username":"alice"},"mentions":[],"mention_everyone":false}})"));
        ws.in.push_back(df.msg(R"({"t":"PRESENCE_UPDATE","s":8,"op":0,"d":{"content":"x","channel_id":"y"}})"));
        std::vector<uint8_t> o; bool txt = false; int n = 0;
        while (t.recv(o, txt) == net::RecvResult::Message) n++;
        CHECK_EQ(n, 4);                                        // the Gateway still gets all four (reduced)
        CHECK_EQ(got.size(), (size_t)3);                       // the handler only the two kinds, not PRESENCE_UPDATE
        if (got.size() == 3) {
            const Message& m = got[0];
            CHECK_STR(m.channelId, "222"); CHECK_STR(m.guildId, "555"); CHECK_STR(m.authorId, "333");
            CHECK_STR(m.authorName, "bob"); CHECK_STR(m.authorGlobal, "Bobby"); CHECK_STR(m.content, "hello \"world\" caf? ?");
            CHECK_EQ(m.mentionIds.size(), (size_t)2); CHECK_STR(m.mentionIds[0], "111"); CHECK_STR(m.mentionIds[1], "444");
            CHECK_EQ(m.mentionNames.size(), (size_t)2); CHECK_STR(m.mentionNames[0], "Zed Z"); CHECK_STR(m.mentionNames[1], "plain");
            CHECK(m.mentionEveryone); CHECK_EQ(m.msgType, 0); CHECK(m.userId.empty());
            CHECK_STR(got[1].channelId, "777"); CHECK_EQ(got[1].ringing.size(), (size_t)2); CHECK_STR(got[1].ringing[0], "111");
            CHECK(got[1].authorId.empty()); CHECK(got[1].mentionIds.empty());
            CHECK_EQ(got[2].msgType, 19); CHECK(got[2].content.empty()); CHECK(got[2].guildId.empty()); CHECK_STR(got[2].authorName, "alice");
        }
    }
    return check::finish("test_skim");
}
