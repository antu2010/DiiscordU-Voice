// dv_library: paging and error handling on top of a fake Discord (the real discord::Api sits behind the same Getter).
#include "../../voice-plugin/src/dv_library.h"
#include "../../voice-plugin/src/dv_config.h"
#include "check.h"

using namespace dv;
using namespace dv::library;

static std::string guilds(int from, int count) {
    std::string b = "[";
    for (int i = 0; i < count; i++) { if (i) b += ","; b += "{\"id\":\"" + std::to_string(1000 + from + i) + "\",\"name\":\"Server " + std::to_string(from + i) + "\"}"; }
    return b + "]";
}

int main() {
    // ---- servers: pages of 200 are followed with after=<last id>
    {
        std::vector<std::string> paths;
        Getter get = [&](const std::string& p) {
            paths.push_back(p);
            Reply r; r.ok = true; r.status = 200;
            if (p.find("after=") == std::string::npos) r.body = guilds(0, 200);
            else if (p.find("after=1199") != std::string::npos) r.body = guilds(200, 37);
            else r.body = "[]";
            return r;
        };
        std::vector<Server> s; std::string err;
        CHECK(fetchServers(get, s, err));
        CHECK_EQ(s.size(), (size_t)237);
        CHECK_EQ(paths.size(), (size_t)2);
        CHECK_STR(paths[0], "/users/@me/guilds?limit=200");
        CHECK_STR(paths[1], "/users/@me/guilds?limit=200&after=1199");
    }
    // ---- failures give a short, user-facing line (and a rejected token says to sign in again in DiiscordU)
    {
        std::vector<Server> s; std::string err;
        Getter unauthorized = [](const std::string&) { Reply r; r.status = 401; r.error = "401: Unauthorized"; return r; };
        CHECK(!fetchServers(unauthorized, s, err)); CHECK_STR(err, "Sign in again in DiiscordU");
        Getter offline = [](const std::string&) { Reply r; r.error = "Rate limited, try again in 12 s"; return r; };
        CHECK(!fetchServers(offline, s, err)); CHECK_STR(err, "Rate limited, try again in 12 s");
        Getter junk = [](const std::string&) { Reply r; r.ok = true; r.status = 200; r.body = "{\"message\":\"x\"}"; return r; };
        CHECK(!fetchServers(junk, s, err)); CHECK_STR(err, "Unexpected answer from Discord");
    }
    // ---- channels: an id that is not id-shaped never reaches a URL path
    {
        std::vector<VoiceChannel> v; std::string err; int calls = 0;
        Getter get = [&](const std::string& p) { calls++; Reply r; r.ok = true; r.status = 200; r.body = R"([{"id":"5","type":2,"name":"Lounge"},{"id":"6","type":0,"name":"chat"}])"; return r; };
        CHECK(!fetchVoiceChannels(get, "../../users/@me", v, err));
        CHECK(!fetchVoiceChannels(get, "", v, err));
        CHECK_EQ(calls, 0);
        CHECK(fetchVoiceChannels(get, "123", v, err));
        CHECK_EQ(v.size(), (size_t)1);
        Getter none = [](const std::string&) { Reply r; r.ok = true; r.status = 200; r.body = R"([{"id":"6","type":0,"name":"chat"}])"; return r; };
        CHECK(!fetchVoiceChannels(none, "123", v, err)); CHECK_STR(err, "No voice channels here");
    }
    // ---- settings round trip and sanitising
    {
        Settings s; s.account = "alt"; s.muteOnJoin = true; s.micGain = 9999; s.route = 9; s.idleGatewaySec = 1; s.status = 7;
        sanitize(s);
        CHECK_EQ(s.micGain, 400); CHECK_EQ(s.route, 3); CHECK_EQ(s.idleGatewaySec, 5); CHECK_EQ(s.status, 2);
        Settings t; CHECK(parse(serialize(s), t));
        CHECK_STR(t.account, "alt"); CHECK(t.muteOnJoin); CHECK_EQ(t.micGain, 400);
        Settings u; CHECK(!parse("not json", u)); CHECK(parse("{}", u)); CHECK_EQ(u.micGain, 100); CHECK(u.echoCancel);
        CHECK(parse("{\"mic_gain\":\"loud\",\"route\":2}", u)); CHECK_EQ(u.micGain, 100); CHECK_EQ(u.route, 2);
    }
    return check::finish("test_library");
}
