// dv_session.h -- the plugin's one voice session: a lazily opened Discord gateway connection, DiiscordU's VoiceClient on top of it,
// and AudioBridge underneath. Everything runs on ONE worker thread that exists only while there is something to do:
//
//   join()  ->  worker starts  ->  sign in with DiiscordU's saved account  ->  gateway (through the memory-bounded skimmer,
//   dv_skim.h)  ->  READY  ->  VoiceClient::join()  ->  call  ->  leave()  ->  the gateway stays open for a short grace period
//   (so rejoining is instant), then it is closed, the worker ends and every buffer is freed.
//
// While no call is running the plugin costs: this object, the cached lists and nothing else (no thread, no socket, no Opus).
//
// The menu only ever calls the small, non-blocking functions below; view() is cheap and cached for 150 ms (the menu asks every frame).
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "dv_config.h"
#include "dv_library.h"
#include "dv_notify.h"
#include "dv_parse.h"
#include "net/transport.h"
#include "net/udp.h"
#include "util/thread.h"
#include "voice/audio_device.h"
#include "voice/voice_client.h"

namespace dv {

enum class CallPhase { Idle, Connecting, Joining, Active, Failed };

struct PersonView {
    std::string userId, name;
    bool speaking = false, self = false, mutedForMe = false;
    int percent = 100;
};

struct CallView {
    CallPhase phase = CallPhase::Idle;
    std::string label;             // the channel / DM being joined
    std::string error;             // Failed: one short line
    bool muted = false, deafened = false, encrypted = false, micWorking = true, speakerWorking = true;
    uint32_t seconds = 0;
    int micLevel = 0;
    std::vector<PersonView> people;
};

struct Target {
    std::string guildId;           // "" = a DM / group DM call
    std::string channelId;
    std::string label;             // for the menu ("Gaming > Lounge", "Alice")
    std::vector<Person> people;    // known members (a DM's recipients): names for the people list
};

// What the session needs from the outside: the real ones are the defaults; the host tests replace them.
struct Deps {
    std::function<std::unique_ptr<net::ITransport>()> makeGatewaySocket;
    std::function<std::unique_ptr<net::ITransport>()> makeVoiceSocket;
    std::function<std::unique_ptr<net::IUdp>()> makeUdp;
    std::function<bool(library::Identity&, std::string&)> identity;
    std::function<std::unique_ptr<voice::AudioDevice>(const Settings&)> makeAudio;
    std::function<void(const std::string& token, const std::string& channelId)> ringDm;
    std::function<void(const std::string& text, bool error)> notify;                          // an Aroma notification (empty: none)
    std::function<std::string(const std::string& token, const std::string& channelId, const std::string& text)> sendMessage;   // "" = sent, else a short reason
    std::function<std::string(const std::string& token, const std::string& channelId)> callerName;   // who is calling in this DM ("" = unknown)
    std::string mutedPath;         // the muted-sources file ("" = none: tests)
    bool needAudioBridge = true;   // join() refuses without the module (tests: false)
    static Deps real();
};

class Session {
public:
    explicit Session(const Deps& d = Deps::real());
    ~Session();
    static Session& instance();

    // WUPS lifecycle (main.cpp). `inGame` false (a system application): join() refuses.
    void applicationStarted(bool inGame);
    void applicationEnding();

    // "" on success (the worker takes it from here), else one short reason for the menu.
    std::string join(const Target& t, const Settings& s);
    void leave();
    void setMuted(bool m);
    void setDeafened(bool d);
    void applySettings(const Settings& s);                 // live: mic gain, volume, echo cancellation, idle time, notifications (may start
                                                           // or stop the standing Discord connection that message notifications need)
    void setPersonGain(const std::string& userId, int percent, bool muted);
    CallView view();
    void mute(const std::string& key);                       // never notify for this source again (saved to the muted-sources file)
    size_t mutedCount();
    void unmuteAll();                                       // forgets every muted source and deletes the file
    std::string reply(const std::string& channelId, const std::string& text);   // quick reply: "" = queued (the worker sends it and shows the result), else why not
    std::vector<notify::Recent::Item> recentMessages(bool markSeen);   // the last 6 message notifications, newest first (for the menu)
    bool busy();                                           // a call is running or being set up

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// Pure helpers (host-tested).
std::string shortId(const std::string& userId);            // "..1234": the stand-in for an unknown person's name

} // namespace dv
