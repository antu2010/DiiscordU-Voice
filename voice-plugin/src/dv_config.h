// dv_config.h -- the plugin's own settings (voice_plugin.json next to DiiscordU's files; DiiscordU's own files are never touched).
#pragma once

#include <cmath>
#include <string>

namespace dv {

// Peak (0..32767) that goes with a gate level in dBFS; -80 or lower = 0 = no gate.
inline int micGatePeak(int db) { return db <= -80 ? 0 : (int)(32768.0 * std::pow(10.0, db / 20.0)); }

struct Settings {
    std::string account;          // name of the DiiscordU account to use ("" = the one DiiscordU used last)
    bool muteOnJoin = false;
    bool echoCancel = true;
    int micGain = 100;            // percent, 0..400
    int micMaxDelayMs = 100;      // mic audio that waits longer than this (a busy game) is dropped instead of delaying you: 60..300
    int micGateDb = -45;          // the mic gate in dBFS, -80..-20: quieter than this is not sent. -80 = gate off. (DiiscordU's was a fixed -30)
    int outVolume = 100;          // percent, 0..300 (Engine master volume)
    int route = 3;                // 1 TV, 2 GamePad, 3 both (AB_ROUTE_*)
    bool consoleIcon = true;      // appear as a console, like DiiscordU does
    int status = 0;               // 0 online, 1 invisible, 2 do not disturb
    bool ringDm = true;           // starting a call in a DM rings the other person (what DiiscordU's Call button does)
    bool badNetwork = false;      // DiiscordU's "bad connection mode"
    int idleGatewaySec = 30;      // after leaving, keep the connection this long in case you rejoin (5..300)
    // Aroma notifications. notifyMessages != 0 keeps Discord connected during every game (about 0.4 MB of RAM): off by default.
    int notifyMessages = 0;       // 0 off, 1 direct messages + incoming calls, 2 also server messages that mention you
    bool notifyPreview = true;    // show the start of the message text (false: only who wrote)
    bool notifyToast = true;      // show the popup for a message (false: only the sound and the Latest messages page)
    bool notifySound = true;      // play a short chime when a message (or an incoming call) arrives, even with the popup off
    int soundVolume = 70;         // percent, 0..100
    bool overlay = false;         // a permanent Aroma notification: call status in a call, unread messages otherwise (needs a call or message notifications)
    bool notifyEveryone = false;  // @everyone / @here in a server count as a mention (mode "DMs, calls and mentions")
    bool quietInCall = true;      // no message popups or chimes while you are in a voice call (they still go to Latest messages)
    bool writeLog = false;        // write diiscordu_voice_log.txt to the SD root (for bug reports)
    bool notifyCall = true;       // call events: joined, left, failed, ended, and people joining or leaving
};

void sanitize(Settings& s);                                      // puts every value back into its range
bool loadSettings(const char* path, Settings& out);              // false: no file (defaults are in `out`)
bool saveSettings(const char* path, const Settings& s);
std::string serialize(const Settings& s);
bool parse(const std::string& text, Settings& out);

} // namespace dv
