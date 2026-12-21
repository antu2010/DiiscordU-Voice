// dv_browser.h -- the "Pick a voice channel" screen as a plain state machine (no WUPS, no network: the loaders are injected).
//
// This is the part that follows Ufin-BGM's song-list method, so the plugin's menu never holds one item per server or per channel:
//
//     Library   one status line      "Loading..." / "12 servers, 40 DMs" / "Sign in again in DiiscordU (A: try again)"
//     Place     ONE line you step through with Left/Right: Direct messages, then every server   (A: open it)
//     Channel   ONE line you step through the same way: the DM list, or the voice channels of the open server   (A: join)
//
// The menu always has exactly these lines however many servers you are in. Nothing is fetched until the cursor first reaches
// a line that needs it (opening the plugin menu costs nothing), the server list is fetched once and cached, a server's channels
// are fetched when you open it, and only id + name per row is kept (dv_parse.h). A DM IS its own voice channel (a call in it),
// so "Direct messages" is just another place whose channels are your conversations.
//
// Host-tested: tests/host/test_browser.cpp. dv_ui.cpp is the thin WUPS layer that turns pad input into Pad and text into menu lines.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "dv_library.h"
#include "dv_parse.h"
#include "dv_session.h"
#include "dv_text.h"

namespace dv {

namespace btn {
constexpr uint32_t A = 1, B = 2, X = 4, Y = 8, L = 16, R = 32, LEFT = 64, RIGHT = 128, MINUS = 256, PLUS = 512;
}

struct Pad {
    uint32_t down = 0;    // pressed this frame
    uint32_t held = 0;    // held
    bool pressed(uint32_t b) const { return (down & b) != 0; }
    bool isHeld(uint32_t b) const { return (held & b) != 0; }
};

struct Backend {
    std::function<bool(library::Overview&, std::string& error, bool force)> overview;
    std::function<bool(const std::string& serverId, std::vector<VoiceChannel>&, std::string& error)> channels;
    std::function<std::string(const Target&)> join;      // "" = joining, else a short reason
    std::function<void()> leave;
    std::function<void()> toggleMute;
};

class Browser {
public:
    explicit Browser(Backend b) : be_(std::move(b)) {}

    // ---- the three lines (right-hand text) and their input
    std::string libraryText();
    std::string placeText(bool highlighted, int64_t nowMs);
    std::string channelText(bool highlighted, int64_t nowMs);
    void libraryInput(const Pad& p);
    void placeInput(const Pad& p);
    void channelInput(const Pad& p);
    void leftLine() { heldDir_ = 0; heldFrames_ = 0; }     // the cursor left a line: forget the hold-to-repeat

    // ---- for tests / the glue
    int placeCount() const { return load_ == Load::Loaded ? 1 + (int)ov_.servers.size() : 0; }
    int placeIndex() const { return place_; }
    int channelCount() const;
    int channelIndex() const { return chan_; }
    const std::string& note() const { return note_; }
    bool loaded() const { return load_ == Load::Loaded; }

private:
    enum class Load { NotLoaded, Loaded, Failed };
    enum class Chans { None, Loading, Loaded, Failed };
    void ensureLoaded(bool force = false);
    void ensureChannels();
    void browse(const Pad& p, int& idx, int n, int big);
    std::string placeName(int i) const;
    void placeChanged();

    Backend be_;
    Load load_ = Load::NotLoaded;
    library::Overview ov_;
    std::string error_;
    int place_ = 0, chan_ = 0;
    Chans chans_ = Chans::None;
    int chansFor_ = -1;                       // which place the loaded channels belong to
    std::vector<VoiceChannel> vc_;
    std::string chanError_;
    std::string note_;
    int heldDir_ = 0, heldFrames_ = 0;
};

} // namespace dv
