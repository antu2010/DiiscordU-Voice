// dv_browser: the menu state machine with fake loaders: how many loads happen, when, and what each line shows.
#include "../../voice-plugin/src/dv_browser.h"
#include "check.h"

using namespace dv;

struct Rig {
    int overviewCalls = 0, channelCalls = 0;
    std::vector<Target> joined; std::string joinAnswer; int leaves = 0, mutes = 0;
    bool overviewOk = true;
    int nServers = 3;
    Backend be() {
        Backend b;
        b.overview = [this](library::Overview& o, std::string& e, bool) {
            overviewCalls++;
            if (!overviewOk) { e = "Sign in again in DiiscordU"; return false; }
            for (int i = 0; i < nServers; i++) o.servers.push_back({"10" + std::to_string(i), "Server " + std::to_string(i)});
            Dm d; d.id = "900"; d.name = "Alice"; d.people = {{"u1", "Alice"}}; o.dms.push_back(d);
            Dm g; g.id = "901"; g.name = "Raid"; g.group = true; o.dms.push_back(g);
            return true;
        };
        b.channels = [this](const std::string& id, std::vector<VoiceChannel>& v, std::string& e) {
            channelCalls++;
            if (id == "102") { e = "No voice channels here"; return false; }
            VoiceChannel a; a.id = id + "1"; a.name = "Lounge"; VoiceChannel s; s.id = id + "2"; s.name = "Town hall"; s.type = 13;
            v = {a, s}; return true;
        };
        b.join = [this](const Target& t) { joined.push_back(t); return joinAnswer; };
        b.leave = [this] { leaves++; };
        b.toggleMute = [this] { mutes++; };
        return b;
    }
};
static Pad press(uint32_t b) { Pad p; p.down = b; p.held = b; return p; }
static Pad hold(uint32_t b) { Pad p; p.held = b; return p; }

int main() {
    // ---- nothing is fetched until a line is touched; the menu has the same three lines whatever the size of the account
    {
        Rig r; Browser b(r.be());
        CHECK_STR(b.libraryText(), "Loading...");
        CHECK_STR(b.placeText(false, 0), "Loading...");
        CHECK_EQ(r.overviewCalls, 0);
        b.libraryInput(Pad());
        CHECK_EQ(r.overviewCalls, 1);
        b.placeInput(Pad()); b.channelInput(Pad());
        CHECK_EQ(r.overviewCalls, 1);                                  // loaded once, however many lines ask
        CHECK_STR(b.libraryText(), "3 servers, 2 DMs");
        CHECK_STR(b.placeText(true, 0), "< 1/4  Direct messages (2) >");   // place 0 = the DMs, then the servers
        CHECK_STR(b.channelText(true, 0), "< 1/2  Alice >");
    }
    // ---- a huge account is still three lines (and no per-row work): 400 servers
    {
        Rig r; r.nServers = 400; Browser b(r.be());
        b.placeInput(Pad());
        CHECK_EQ(b.placeCount(), 401);
        CHECK(b.placeText(true, 0).size() <= text::kValueBytes);
    }
    // ---- browse places, open one, browse its channels, join
    {
        Rig r; Browser b(r.be());
        b.placeInput(Pad());
        b.placeInput(press(btn::RIGHT));                               // Server 0
        CHECK_EQ(b.placeIndex(), 1);
        CHECK_EQ(r.channelCalls, 0);                                   // moving the cursor loads nothing
        b.placeInput(press(btn::A));                                   // open: its channels are fetched now
        CHECK_EQ(r.channelCalls, 1);
        CHECK_STR(b.channelText(true, 0), "< 1/2  Lounge >");
        b.channelInput(press(btn::RIGHT));
        CHECK_STR(b.channelText(true, 0), "< 2/2  (stage) Town hall >");
        r.joinAnswer = "";
        b.channelInput(press(btn::A));
        CHECK_EQ(r.joined.size(), (size_t)1);
        CHECK_STR(r.joined[0].guildId, "100"); CHECK_STR(r.joined[0].channelId, "1002");
        CHECK_STR(r.joined[0].label, "Server 0 > Town hall");
        CHECK(b.libraryText().find("Joining: Server 0 > Town hall") == 0);
        // a refusal is shown, not hidden
        r.joinAnswer = "Start a game first: voice works inside games";
        b.channelInput(press(btn::A));
        CHECK_STR(b.libraryText(), "Start a game first: voice works inside games");
        // moving to another place forgets the old channels and the old note
        b.placeInput(press(btn::RIGHT));
        CHECK(b.note().empty());
        CHECK_EQ(b.channelIndex(), 0);
        CHECK_EQ(r.channelCalls, 1);
        // a server with no voice channels says so (and is not asked again)
        b.placeInput(Pad());                                           // (a real pad releases the button between presses)
        b.placeInput(press(btn::RIGHT));
        b.placeInput(press(btn::A));
        CHECK_EQ(r.channelCalls, 2);
        CHECK_STR(b.channelText(true, 0), "No voice channels here");
        b.channelInput(press(btn::A)); b.channelInput(press(btn::A));
        CHECK_EQ(r.channelCalls, 2);
        // coming back to the first server fetches again (a small cache lives in the library, not here)
        b.placeInput(press(btn::LEFT));
        b.channelInput(Pad());                                         // highlighting the channel line loads it by itself
        CHECK_EQ(r.channelCalls, 3);
    }
    // ---- DMs: joining one is a call in that channel (no guild id), with its people
    {
        Rig r; Browser b(r.be());
        b.channelInput(Pad());
        b.channelInput(press(btn::A));
        CHECK_EQ(r.joined.size(), (size_t)1);
        CHECK_STR(r.joined[0].guildId, ""); CHECK_STR(r.joined[0].channelId, "900"); CHECK_STR(r.joined[0].label, "Alice");
        CHECK_EQ(r.joined[0].people.size(), (size_t)1);
        b.channelInput(press(btn::RIGHT));
        CHECK_STR(b.channelText(true, 0), "< 2/2  (group) Raid >");
        b.channelInput(press(btn::X)); CHECK_EQ(r.mutes, 1);
        b.channelInput(press(btn::Y)); CHECK_EQ(r.leaves, 1);
    }
    // ---- hold-to-repeat and L/R jumps
    {
        Rig r; r.nServers = 30; Browser b(r.be());
        b.placeInput(Pad());
        b.placeInput(hold(btn::RIGHT)); CHECK_EQ(b.placeIndex(), 1);        // the press moves one
        for (int i = 0; i < 20; i++) b.placeInput(hold(btn::RIGHT));
        CHECK_EQ(b.placeIndex(), 1);                                        // nothing until the repeat delay
        for (int i = 0; i < 12; i++) b.placeInput(hold(btn::RIGHT));
        CHECK(b.placeIndex() > 1);
        const int at = b.placeIndex();
        b.placeInput(Pad()); b.placeInput(press(btn::R));
        CHECK_EQ(b.placeIndex(), (at + 10) % b.placeCount());
        b.placeInput(press(btn::L)); CHECK_EQ(b.placeIndex(), at);
    }
    // ---- a failed load says why and A retries
    {
        Rig r; r.overviewOk = false; Browser b(r.be());
        b.libraryInput(Pad());
        CHECK_STR(b.libraryText(), "Sign in again in DiiscordU (A: try again)");
        b.libraryInput(Pad()); CHECK_EQ(r.overviewCalls, 1);                // no retry storm while it just sits there
        r.overviewOk = true;
        b.libraryInput(press(btn::A));
        CHECK_EQ(r.overviewCalls, 2);
        CHECK(b.loaded());
    }
    return check::finish("test_browser");
}
