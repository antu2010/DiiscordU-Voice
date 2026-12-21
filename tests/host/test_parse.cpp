// Host tests for dv_parse: the SAX list readers, against bodies shaped like Discord's.
#include <string>
#include <vector>

#include "../../voice-plugin/src/dv_parse.h"
#include "check.h"

using namespace dv;

int main() {
    // ---- /users/@me/guilds
    {
        const std::string body = R"([
          {"id":"300","name":"zeta club","icon":"abc","owner":true,"permissions":"4398046511103","features":["A","B"]},
          {"id":"100","name":"Alpha","icon":null,"owner":false,"permissions":"0","features":[]},
          {"id":"200","name":"beta","icon":"x"}])";
        std::vector<Server> s;
        CHECK(parseServers(body, s));
        CHECK_EQ(s.size(), (size_t)3);
        CHECK_STR(s[0].name, "Alpha");          // sorted by name, case-insensitively
        CHECK_STR(s[1].name, "beta");
        CHECK_STR(s[2].name, "zeta club");
        CHECK_STR(s[2].id, "300");
        CHECK_STR(lastId(s), "300");
    }
    // an error answer is not a list
    {
        std::vector<Server> s;
        CHECK(!parseServers(R"({"message":"401: Unauthorized","code":0})", s));
        CHECK(s.empty());
        CHECK(!parseServers("not json at all", s));
        CHECK(!parseServers("", s));
        CHECK(parseServers("[]", s));
        CHECK(s.empty());
    }
    // ---- /guilds/{id}/channels: only voice + stage, in Discord's order, ignoring permission overwrites
    {
        const std::string body = R"([
          {"id":"1","type":4,"name":"Text","position":0,"permission_overwrites":[]},
          {"id":"2","type":0,"name":"general","position":0,"parent_id":"1","topic":"hello, world",
           "permission_overwrites":[{"id":"9","type":0,"allow":"1","deny":"2"}]},
          {"id":"3","type":4,"name":"Voice","position":1},
          {"id":"4","type":2,"name":"Lounge","position":1,"parent_id":"3","bitrate":64000,"user_limit":0,
           "permission_overwrites":[{"id":"8","type":1,"allow":"0","deny":"1048576"}]},
          {"id":"5","type":2,"name":"Games","position":0,"parent_id":"3"},
          {"id":"6","type":13,"name":"Town hall","position":2,"parent_id":"3"},
          {"id":"7","type":2,"name":"Loose","position":5}])";
        std::vector<VoiceChannel> v;
        CHECK(parseVoiceChannels(body, v));
        CHECK_EQ(v.size(), (size_t)4);
        CHECK_STR(v[0].name, "Loose");          // outside any category: first
        CHECK_STR(v[1].name, "Games");          // then the category "Voice" by position
        CHECK_STR(v[2].name, "Lounge");
        CHECK_STR(v[3].name, "Town hall");
        CHECK(v[3].stage());
        CHECK(!v[0].stage());
        CHECK_STR(v[1].id, "5");
    }
    // ---- /users/@me/channels: names, recency order, groups
    {
        const std::string body = R"([
          {"id":"10","type":1,"last_message_id":"500","recipients":[{"id":"u1","username":"alice","global_name":"Alice A","avatar":"zz","discriminator":"0"}]},
          {"id":"11","type":3,"name":"Raid night","last_message_id":"9000","recipients":[{"id":"u2","username":"bob","global_name":null},{"id":"u3","username":"carol"}]},
          {"id":"12","type":3,"last_message_id":"700","recipients":[{"id":"u2","username":"bob","global_name":null},{"id":"u3","username":"carol","global_name":"Carol"}]},
          {"id":"13","type":1,"recipients":[{"id":"u4","username":"dave"}]},
          {"id":"14","type":5,"name":"not a dm"}])";
        std::vector<Dm> d;
        CHECK(parseDms(body, d));
        CHECK_EQ(d.size(), (size_t)4);
        CHECK_STR(d[0].id, "11");               // most recent message first
        CHECK_STR(d[0].name, "Raid night");
        CHECK(d[0].group);
        CHECK_EQ(d[0].people.size(), (size_t)2);
        CHECK_STR(d[0].people[0].name, "bob");   // global_name null -> username
        CHECK_STR(d[1].id, "12");
        CHECK_STR(d[1].name, "bob, Carol");      // an unnamed group is named after its members
        CHECK_STR(d[2].id, "10");
        CHECK_STR(d[2].name, "Alice A");         // global_name wins over username
        CHECK(!d[2].group);
        CHECK_STR(d[2].people[0].id, "u1");
        CHECK_STR(d[3].id, "13");                // never had a message: last
        CHECK_STR(d[3].name, "dave");
    }
    // ---- caps and truncated JSON
    {
        std::string body = "[";
        for (int i = 0; i < 1000; i++) { if (i) body += ","; body += "{\"id\":\"" + std::to_string(1000 + i) + "\",\"name\":\"s" + std::to_string(i) + "\"}"; }
        body += "]";
        std::vector<Server> s;
        bool truncated = false;
        CHECK(parseServers(body, s, &truncated));
        CHECK_EQ(s.size(), kMaxServers);
        CHECK(truncated);
        std::vector<Server> t;
        CHECK(!parseServers(body.substr(0, body.size() / 20), t));   // cut in the middle, before the cap: invalid
        CHECK(parseServers(body.substr(0, body.size() / 2), t));     // cut after the cap was reached: what we have is shown
    }
    // ---- unusual values never break the walk
    {
        std::vector<Dm> d;
        CHECK(parseDms(R"([{"id":"1","type":1,"recipients":[],"deep":{"a":{"b":{"c":{"d":{"e":[1,2,{"id":"x"}]}}}}}}])", d));
        CHECK_EQ(d.size(), (size_t)1);
        CHECK_STR(d[0].name, "Direct message");
    }
    return check::finish("test_parse");
}
