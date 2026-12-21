// dv_parse.h -- turns Discord's REST lists into the small records the menu needs, WITHOUT building a JSON tree.
//
// Why: Ufin-BGM's song list never holds a whole library: it asks the server for one page at a time and keeps only
// id + name per row. Discord has no paging on these three lists (your servers, a server's channels, your DMs): the answer
// is one JSON document. DiiscordU parses such a document into a full nlohmann tree (roughly 5-10 times its size, every channel
// with its permission overwrites, topics, recipients' avatars ...). A plugin cannot afford that, so this file reads the text
// with nlohmann's SAX interface instead: the parser walks the document once, calls back for every value, and the handler
// keeps only the few fields below. Peak memory = the response text + one row. Host-tested: tests/host/test_parse.cpp.
#pragma once

#include <string>
#include <vector>

namespace dv {

struct Person { std::string id, name; };

// "Direct messages" is not a server: the list of servers the account is in.
struct Server { std::string id, name; };

// A voice (type 2) or stage (type 13) channel of one server, in the order Discord shows them.
struct VoiceChannel {
    std::string id, name;
    int type = 2;
    bool stage() const { return type == 13; }
};

// A direct message or group DM: it IS its own voice channel (a call in it).
struct Dm {
    std::string id, name;        // name: the other person, or the group's name / the members' names
    bool group = false;
    std::vector<Person> people;  // up to kMaxPeople recipients (to name the people in the call)
};

constexpr size_t kMaxServers = 400;
constexpr size_t kMaxVoiceChannels = 200;
constexpr size_t kMaxDms = 300;
constexpr size_t kMaxPeople = 9;

// All three return false when `body` is not a JSON array (an error answer such as {"message": "..."}), or is not JSON at all.
// `*truncated` (optional) tells that the cap was reached and the rest was ignored.
bool parseServers(const std::string& body, std::vector<Server>& out, bool* truncated = nullptr);          // sorted by name
bool parseVoiceChannels(const std::string& body, std::vector<VoiceChannel>& out, bool* truncated = nullptr); // Discord's order
bool parseDms(const std::string& body, std::vector<Dm>& out, bool* truncated = nullptr);                  // most recent first

// The last server id of a `/users/@me/guilds` page, for the `after=` of the next one ("" when empty).
std::string lastId(const std::vector<Server>& s);

// Snowflakes: shorter = older; equal lengths compare as text.
bool snowflakeLess(const std::string& a, const std::string& b);

} // namespace dv
