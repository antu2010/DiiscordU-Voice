#include "dv_session.h"

#include <algorithm>
#include <cstdio>
#include <set>

#include <nlohmann/json.hpp>

#include "discord/gateway.h"
#include "discord/api.h"
#include "discord/presence.h"
#include "dv_audio_bridge.h"
#include "dv_log.h"
#include "dv_paths.h"
#include "dv_notify.h"
#include "dv_skim.h"
#include "dv_text.h"
#include "dv_version.h"
#include "net/net_time.h"
#include "net/udp.h"
#include "net/ws_client.h"
#include "util/json_safe.h"
#include "util/secure_zero.h"
#include "util/version.h"
#include "voice/engine.h"

#include <audiobridge/audiobridge.h>

namespace dv {

std::string shortId(const std::string& id) { return id.size() <= 4 ? ".." + id : ".." + id.substr(id.size() - 4); }

Deps Deps::real() {
    Deps d;
    d.mutedPath = DV_SD_ROOT "/diiscordu_voice_muted.txt";
    d.makeGatewaySocket = [] {
        auto ws = std::make_unique<net::WsClient>();
        ws->setExtraHeaders("User-Agent: " + dcu::userAgent() + "\r\n");
        return std::unique_ptr<net::ITransport>(std::move(ws));
    };
    d.makeVoiceSocket = d.makeGatewaySocket;
    d.makeUdp = [] { return std::unique_ptr<net::IUdp>(new net::UdpSocket()); };
    d.identity = [](library::Identity& id, std::string& err) { return library::identity(id, err); };
    d.makeAudio = [](const Settings& s) {
        AudioOptions o;
        o.route = (uint32_t)s.route;
        return std::unique_ptr<voice::AudioDevice>(new AbAudioDevice(o));
    };
    d.ringDm = [](const std::string& token, const std::string& channelId) {
        discord::Api api;
        api.setToken(token);
        api.ringCall(channelId);
    };
    d.notify = [](const std::string& text, bool error) { notify::show(text, error); };
    d.sendMessage = [](const std::string& token, const std::string& channelId, const std::string& text) -> std::string {
        if (token.empty() || !djson::isSafeId(channelId) || text.empty()) return "can't send";
        discord::Api api;
        api.setToken(token);
        discord::Message created;
        std::string error;
        if (api.sendMessage(channelId, text, std::string(), &created, error)) return std::string();
        return error.empty() ? std::string("Discord said no") : text::clip(error, 40);
    };
    d.callerName = [](const std::string& token, const std::string& channelId) -> std::string {
        if (token.empty() || !djson::isSafeId(channelId)) return std::string();
        discord::Api api;
        api.setToken(token);
        const discord::ApiResult r = api.request("GET", "/channels/" + channelId);       // one small request, only for an incoming call
        if (!r.ok) return std::string();
        // A small document (one channel): nlohmann directly, no exceptions (parse(.., false) returns "discarded" on bad input).
        const nlohmann::json j = nlohmann::json::parse(r.body, nullptr, false);
        if (j.is_discarded() || !j.is_object()) return std::string();
        auto text = [](const nlohmann::json& o, const char* k) -> std::string {
            const auto it = o.find(k);
            if (it == o.end() || !it->is_string()) return std::string();
            std::string v = it->get<std::string>();
            return v.size() > 40 ? v.substr(0, 40) : v;
        };
        std::string name;
        const auto rec = j.find("recipients");
        if (rec != j.end() && rec->is_array()) {
            size_t n = 0;
            for (const nlohmann::json& u : *rec) {
                if (!u.is_object() || ++n > 8) continue;
                std::string nm = text(u, "global_name");
                if (nm.empty()) nm = text(u, "username");
                if (!nm.empty()) name += (name.empty() ? "" : ", ") + nm;
            }
        }
        if (name.empty()) name = text(j, "name");
        return name;
    };
    return d;
}

namespace {
constexpr int kGatewayWaitMs = 25000;     // from join() to READY
constexpr int kMaxStandFails = 3;         // standing connection (notifications): give up after this many failed attempts per game
constexpr int kStandRetryMs = 60000;
constexpr int kStandDelayMs = 60000;      // the standing connection starts a minute into the game: a TLS handshake while it is loading costs it audio / memory
constexpr int kLoopMs = 8;
constexpr size_t kMaxNames = 64;
enum class Cmd { None, Join, Leave };

// One gateway connection: the socket, the skimmer in front of it, and the state machine (discord::Gateway, unchanged).
struct Gw {
    std::unique_ptr<net::ITransport> ws;
    std::unique_ptr<skim::SkimTransport> skim;
    std::unique_ptr<discord::Gateway> gw;
};
} // namespace

struct Session::Impl {
    Deps deps;
    std::mutex mu;                 // everything below up to `worker`
    Cmd cmd = Cmd::None;
    Target target;
    Settings settings;
    bool inGame = false, alive = false, stopAll = false;
    CallPhase phase = CallPhase::Idle;
    std::string label, error;
    std::map<std::string, std::string> names;
    std::map<std::string, std::pair<int, bool>> gains;
    std::shared_ptr<voice::VoiceClient> vc;
    std::string selfId;
    CallView cached;
    int64_t cachedAt = -1000;

    std::mutex outMu;              // frames for the gateway, queued by the VoiceClient from any thread
    std::vector<std::string> out;

    // notifications (settings are written by the menu thread, everything else by the worker)
    std::atomic<int> nMode{0};
    std::atomic<bool> nPreview{true}, nCall{true}, nToast{true}, nSound{true}, nOverlay{false};
    std::atomic<int> nVolume{70};
    std::atomic<bool> soundReq{false};       // play the chime (set by the skimmer callback, served by the worker)
    std::mutex muteMu;
    std::set<std::string> muted;             // "g<guild id>" (a whole server) or "c<channel id>" (a DM / group DM)
    std::atomic<bool> nEveryone{false}, nQuiet{true};
    int64_t nextStats = 0;
    voice::Engine::Stats lastStats{};
    bool isMuted(const std::string& key) { std::lock_guard<std::mutex> l(muteMu); return muted.count(key) > 0; }
    void loadMuted();
    std::mutex replyMu;
    std::vector<std::pair<std::string, std::string>> replies;   // quick replies waiting for the worker (channel id, text), at most 4
    notify::Recent recent;                   // the last 6 message notifications (the menu reads it)
    std::atomic<bool> standing{false};       // keep the gateway open for message notifications
    std::atomic<bool> standRetry{false};     // the menu switched notifications on: forget earlier failures

    util::Thread worker;
    // worker-thread only
    notify::Queue nq;
    bool wasActive = false, failShown = false;
    std::set<std::string> prevPeople;
    int64_t activeAt = 0, nextPoll = 0, nextStand = 0, standStarted = 0;
    int standFails = 0;
    uint64_t soundStream = 0;                // the chime's AudioBridge stream while it plays (AB_Stream is an integer handle)
    int64_t soundEnd = 0, nextOverlay = 0;
    bool overlayOn = false;
    std::string lastCallCh;                  // dedupe: a call is announced by CALL_CREATE and by the "started a call" message
    int64_t lastCallAt = -100000;
    std::string lastOverlay;
    bool standInit = false;
    std::unique_ptr<Gw> g;
    std::unique_ptr<voice::AudioDevice> audio;
    library::Identity id;
    bool joining = false, ready = false, fatal = false;
    int64_t joinStarted = 0, idleSince = 0;
    Target joinTarget;
    Settings joinSettings;

    explicit Impl(const Deps& d) : deps(d) {}

    static void entry(void* p) { static_cast<Impl*>(p)->run(); }
    void run();
    void fail(const std::string& why);
    void startJoin(const Target& t, const Settings& s);
    void createVoice();
    void doLeave();
    void teardownGateway();
    void connectGateway(const Settings& s);
    void flushOut();
    bool startWorker();                            // caller has set alive = true under mu
    void say(const std::string& text, bool error = false) { nq.push(text, error); }
    void onSkimEvent(const skim::Message& m);      // MESSAGE_CREATE / CALL_CREATE straight from the skimmer
    void pollCall(int64_t now);
    void serviceSound(int64_t now);
    void serviceReplies();
    void announceCall(const std::string& channelId, const std::string& who);
    void serviceOverlay(int64_t now);
    void stopOverlay();
    std::string overlayText();
    void loadSettings(const Settings& s) {
        nMode = s.notifyMessages; nPreview = s.notifyPreview; nCall = s.notifyCall;
        nEveryone = s.notifyEveryone; nQuiet = s.quietInCall; nToast = s.notifyToast; nSound = s.notifySound; nVolume = s.soundVolume; nOverlay = s.overlay;
    }
    void onDispatch(const std::string& ev, djson::View d);
    std::string nameOf(const std::string& userId);
};

Session::Session(const Deps& d) : p_(new Impl(d)) {}
Session::~Session() { applicationEnding(); }

Session& Session::instance() {
    static Session s;
    return s;
}

std::string Session::Impl::nameOf(const std::string& userId) {
    const auto f = names.find(userId);
    return f != names.end() && !f->second.empty() ? f->second : "User " + shortId(userId);
}

// ------------------------------------------------------------------------------------------------ menu-side API

void Session::applicationStarted(bool inGame) {
    p_->loadMuted();
    {
        std::lock_guard<std::mutex> l(p_->mu);
        p_->inGame = inGame;
        p_->stopAll = false;
    }
    if (inGame && p_->deps.needAudioBridge) {
        const AB_Result r = AB_Init("DiiscordU Voice");
        if (!AB_Succeeded(r)) DV_LOG("AudioBridge: %s (voice needs the AudioBridge module)", AB_ResultToString(r));
    }
}

void Session::applicationEnding() {
    {
        std::lock_guard<std::mutex> l(p_->mu);
        p_->stopAll = true;
        p_->inGame = false;
        p_->standing = false;
    }
    p_->worker.join();                         // the worker leaves the call and closes everything on its way out
    {
        std::lock_guard<std::mutex> l(p_->mu);
        p_->alive = false; p_->cmd = Cmd::None; p_->phase = CallPhase::Idle; p_->error.clear(); p_->vc.reset();
    }
    if (p_->deps.needAudioBridge) AB_Shutdown();
    library::clearIdentity();
}

std::string Session::join(const Target& t, const Settings& s) {
    if (t.channelId.empty() || !djson::isSafeId(t.channelId) || (!t.guildId.empty() && !djson::isSafeId(t.guildId))) return "Not a channel";
    bool start = false;
    {
        std::lock_guard<std::mutex> l(p_->mu);
        if (!p_->inGame) return "Start a game first: voice works inside games";
        if (p_->deps.needAudioBridge && !AB_IsAvailable()) return "Install the AudioBridge module";
        p_->cmd = Cmd::Join;
        p_->target = t;
        p_->settings = s;
        p_->loadSettings(s);
        p_->phase = CallPhase::Connecting;
        p_->label = t.label;
        p_->error.clear();
        p_->cachedAt = -1000;
        if (!p_->alive) { p_->alive = true; start = true; }
    }
    if (start) {
        p_->worker.join();                     // a previous worker that has just finished
        if (!p_->worker.start(&Impl::entry, p_.get(), 256 * 1024, 20)) {
            std::lock_guard<std::mutex> l(p_->mu);
            p_->alive = false; p_->phase = CallPhase::Failed; p_->error = "Could not start the voice thread";
            return p_->error;
        }
    }
    return "";
}

void Session::leave() {
    std::lock_guard<std::mutex> l(p_->mu);
    if (!p_->alive) { p_->phase = CallPhase::Idle; p_->error.clear(); return; }
    p_->cmd = Cmd::Leave;
    p_->cachedAt = -1000;
}

void Session::setMuted(bool m) { std::shared_ptr<voice::VoiceClient> v; { std::lock_guard<std::mutex> l(p_->mu); v = p_->vc; p_->cachedAt = -1000; } if (v) v->setMuted(m); }
void Session::setDeafened(bool d) { std::shared_ptr<voice::VoiceClient> v; { std::lock_guard<std::mutex> l(p_->mu); v = p_->vc; p_->cachedAt = -1000; } if (v) v->setDeafened(d); }

bool Session::Impl::startWorker() {
    worker.join();                              // a previous worker that has just finished
    return worker.start(&Impl::entry, this, 256 * 1024, 20);
}

void Session::applySettings(const Settings& s) {
    bool start = false;
    {
        std::lock_guard<std::mutex> l(p_->mu);
        p_->settings = s;
        const int before = p_->nMode.load();
        p_->loadSettings(s);
        const bool stand = p_->inGame && !p_->stopAll && s.notifyMessages > 0;
        p_->standing = stand;
        if (stand && before == 0) p_->standRetry = true;
        if (stand && !p_->alive) { p_->alive = true; start = true; }       // message notifications need the gateway open: start the worker
    }
    if (start && !p_->startWorker()) {
        std::lock_guard<std::mutex> l(p_->mu);
        p_->alive = false;
        DV_LOG("notifications: could not start the worker thread");
    }
    voice::Engine& e = voice::Engine::instance();     // these setters are plain atomics: fine at any time
    e.setEchoCancel(s.echoCancel);
    e.setMicGainPercent(s.micGain);
    e.setMicGatePeak(micGatePeak(s.micGateDb));
    e.setMicMaxBacklogMs(s.micMaxDelayMs);
    e.setMasterVolumePercent(s.outVolume);
}

void Session::setPersonGain(const std::string& userId, int percent, bool muted) {
    std::shared_ptr<voice::VoiceClient> v;
    {
        std::lock_guard<std::mutex> l(p_->mu);
        p_->gains[userId] = {percent, muted};
        v = p_->vc;
        p_->cachedAt = -1000;
    }
    if (v) v->setUserGain(userId, percent, muted);
}

bool Session::busy() {
    std::lock_guard<std::mutex> l(p_->mu);
    return p_->alive && (p_->phase == CallPhase::Connecting || p_->phase == CallPhase::Joining || p_->phase == CallPhase::Active);
}

CallView Session::view() {
    std::shared_ptr<voice::VoiceClient> v;
    CallView out;
    std::map<std::string, std::string> names;
    std::map<std::string, std::pair<int, bool>> gains;
    {
        std::lock_guard<std::mutex> l(p_->mu);
        const int64_t now = nettime::nowMs();
        if (now - p_->cachedAt < 150) return p_->cached;
        p_->cachedAt = now;
        out.phase = p_->phase; out.label = p_->label; out.error = p_->error;
        v = p_->vc; names = p_->names; gains = p_->gains;
    }
    if (v && (out.phase == CallPhase::Joining || out.phase == CallPhase::Active || out.phase == CallPhase::Failed)) {
        const voice::CallInfo ci = v->info();
        switch (ci.state) {
            case voice::CallState::Active: out.phase = CallPhase::Active; break;
            case voice::CallState::Failed: out.phase = CallPhase::Failed; out.error = ci.error.empty() ? "The call failed" : ci.error; break;
            case voice::CallState::Joining: case voice::CallState::Connecting: out.phase = CallPhase::Joining; break;
            case voice::CallState::Idle: break;
        }
        out.muted = ci.muted; out.deafened = ci.deafened; out.encrypted = ci.encrypted;
        out.micWorking = ci.micWorking; out.speakerWorking = ci.speakerWorking; out.seconds = ci.seconds; out.micLevel = ci.micLevel;
        for (const voice::Participant& p : ci.participants) {
            PersonView pv;
            pv.userId = p.userId; pv.self = p.self; pv.speaking = p.speaking;
            const auto n = names.find(p.userId);
            pv.name = p.self ? "You" : (n != names.end() && !n->second.empty() ? n->second : "User " + shortId(p.userId));
            const auto g = gains.find(p.userId);
            if (g != gains.end()) { pv.percent = g->second.first; pv.mutedForMe = g->second.second; }
            out.people.push_back(std::move(pv));
        }
    }
    std::lock_guard<std::mutex> l(p_->mu);
    p_->cached = out;
    return out;
}

// ------------------------------------------------------------------------------------------------ worker

void Session::Impl::fail(const std::string& why) {
    DV_LOG("session: %s", why.c_str());
    if (nCall.load()) say("Call failed: " + why, true);
    std::lock_guard<std::mutex> l(mu);
    phase = CallPhase::Failed;
    error = why;
    cachedAt = -1000;
}

void Session::Impl::flushOut() {
    std::vector<std::string> frames;
    { std::lock_guard<std::mutex> l(outMu); frames.swap(out); }
    if (g && g->gw && g->gw->state() == discord::GatewayState::Ready) for (const std::string& f : frames) g->gw->send_json(f);
}

void Session::Impl::onDispatch(const std::string& ev, djson::View d) {
    auto str = [d](const char* k) {
        const std::string key = k;
        if (key == "token") return d.str(k, djson::kMaxToken);
        if (key == "endpoint") return d.str(k, djson::kMaxUrl);
        return d.id(k);
    };
    if (ev == "READY") {
        std::lock_guard<std::mutex> l(mu);
        selfId = d["user"].id("id");
        ready = !selfId.empty();
        DV_LOG("gateway READY (%s)", ready ? "signed in" : "no user id");
    } else if (ev == "VOICE_STATE_UPDATE") {
        const djson::View u = d["member"]["user"];
        if (u.isObject()) {                                   // remember who this is: the people list shows names, not numbers
            std::string name = d["member"].isObject() && d["member"]["nick"].isString() ? d["member"].str("nick", djson::kMaxName) : std::string();
            if (name.empty()) name = u["global_name"].isString() ? u.str("global_name", djson::kMaxName) : std::string();
            if (name.empty()) name = u.str("username", djson::kMaxName);
            const std::string uid = u.id("id");
            std::lock_guard<std::mutex> l(mu);
            if (!uid.empty() && !name.empty() && (names.size() < kMaxNames || names.count(uid))) names[uid] = name;
        }
        std::shared_ptr<voice::VoiceClient> v;
        { std::lock_guard<std::mutex> l(mu); v = vc; }
        if (v) v->onVoiceState(str("user_id"), str("session_id"), str("channel_id"), d.flag("mute"), d.flag("deaf"));
    } else if (ev == "VOICE_SERVER_UPDATE") {
        std::shared_ptr<voice::VoiceClient> v;
        { std::lock_guard<std::mutex> l(mu); v = vc; }
        const std::string id2 = str("guild_id").empty() ? str("channel_id") : str("guild_id");
        if (v) v->onVoiceServer(str("token"), str("endpoint"), id2);
    }
}

// ---- notifications

void Session::Impl::onSkimEvent(const skim::Message& m) {
    const int mode = nMode.load();
    if (mode == 0) return;
    std::string self;
    { std::lock_guard<std::mutex> l(mu); self = selfId; }
    DV_LOG("event %s dm=%d type=%d", m.type.c_str(), (int)m.guildId.empty(), m.msgType);
    if (self.empty()) return;
    if (m.type == "MESSAGE_CREATE") {
        if (m.authorId.empty() || m.authorId == self) return;                    // nothing from ourselves
        if (m.msgType == 3 && m.guildId.empty()) {                               // "X started a call": the same thing as CALL_CREATE, as a fallback
            DV_LOG("notifications: call message from a DM");
            announceCall(m.channelId, text::pickName(m.authorGlobal, m.authorName));
            return;
        }
        if (m.msgType != 0 && m.msgType != 19) return;                           // plain messages and replies only (no joins, pins, calls ...)
        const bool dm = m.guildId.empty();
        const std::string muteKey = dm ? "c" + m.channelId : "g" + m.guildId;
        if (isMuted(muteKey)) { DV_LOG("message dropped: muted source"); return; }
        bool mention = false;
        if (!dm) {
            if (mode < 2) return;
            for (const std::string& u : m.mentionIds) if (u == self) mention = true;
            if (!mention && m.mentionEveryone && nEveryone.load()) mention = true;
            if (!mention) { DV_LOG("server message dropped: no mention of you"); return; }   // servers: only when they mention you
        }
        bool inCall;
        { std::lock_guard<std::mutex> l(mu); inCall = vc != nullptr; }
        const bool quiet = inCall && nQuiet.load();                              // in a call: no popup or chime, the page still records it
        std::vector<std::pair<std::string, std::string>> men;
        for (size_t i = 0; i < m.mentionIds.size() && i < m.mentionNames.size(); i++) men.push_back({m.mentionIds[i], m.mentionNames[i]});
        const std::string line = notify::messageText(text::pickName(m.authorGlobal, m.authorName),
                                                     notify::cleanContent(m.content, men), nPreview.load(), mention);
        recent.add(text::clip(text::displayText(line), 100), nettime::nowMs(), m.channelId, muteKey);       // the Latest messages page keeps it whatever the popup setting
        if (quiet) DV_LOG("message kept quiet: you are in a call");
        if (nToast.load() && !quiet) say(line);
        if (nSound.load() && !quiet) soundReq = true;
    } else if (m.type == "CALL_CREATE") {
        bool forMe = false;
        for (const std::string& u : m.ringing) if (u == self) forMe = true;
        DV_LOG("notifications: CALL_CREATE, ringing %d people, %s", (int)m.ringing.size(), forMe ? "for you" : "not for you");
        if (!forMe) return;
        announceCall(m.channelId, std::string());
    }
}

void Session::Impl::announceCall(const std::string& channelId, const std::string& whoIn) {
    const int64_t now = nettime::nowMs();
    if (isMuted("c" + channelId)) { DV_LOG("call dropped: muted source"); return; }
    if (channelId == lastCallCh && now - lastCallAt < 30000) return;            // already announced
    lastCallCh = channelId; lastCallAt = now;
    std::string who = whoIn;
    if (who.empty() && deps.callerName) who = deps.callerName(id.token, channelId);
    const std::string line = who.empty() ? std::string("Incoming Discord call") : "Incoming call: " + who;
    recent.add(text::clip(text::displayText(line), 100), now, channelId, "c" + channelId, who.empty() ? std::string("Discord call") : who, true);
    say(line);                                                                    // calls always get their popup
    DV_LOG("incoming call announced (%s)", who.empty() ? "unknown caller" : "named");
    if (nSound.load()) soundReq = true;
}

// Every 500 ms on the worker: call events for the menu-less player (joined / left / ended / people coming and going).
void Session::Impl::pollCall(int64_t now) {
    std::shared_ptr<voice::VoiceClient> v;
    { std::lock_guard<std::mutex> l(mu); v = vc; }
    if (!v) return;
    const voice::CallInfo ci = v->info();
    if (ci.state == voice::CallState::Active && now >= nextStats) {               // every 5 s in a call: is the plugin getting its CPU time?
        const voice::Engine::Stats st = voice::Engine::instance().stats();
        DV_LOG("call stats /5s: sent=%u (counts only while your voice opens the mic gate; 250 = talking non-stop) micOverrun=%u spkUnder=%u spkOver=%u in=%u lost=%u decodeErr=%u people=%d",
               st.framesSent - lastStats.framesSent, st.micOverruns - lastStats.micOverruns, st.spkUnderruns - lastStats.spkUnderruns,
               st.spkOverflows - lastStats.spkOverflows, st.packetsIn - lastStats.packetsIn, st.lost - lastStats.lost,
               st.decodeErrors - lastStats.decodeErrors, (int)ci.participants.size());
        lastStats = st;
        nextStats = now + 5000;
    }
    if (ci.state == voice::CallState::Active) {
        std::set<std::string> cur;
        for (const voice::Participant& p : ci.participants) if (!p.self && !p.userId.empty()) cur.insert(p.userId);
        if (!wasActive) {
            wasActive = true; activeAt = now; prevPeople = cur;
            DV_LOG("call: active in %s, %d people", joinTarget.guildId.empty() ? "a DM" : "a server", (int)ci.participants.size());
            if (nCall.load()) say("Joined " + joinTarget.label);
            return;
        }
        if (now - activeAt > 3000 && nCall.load()) {                              // the first seconds list who was already there
            std::vector<std::string> in, outp;
            for (const std::string& u : cur) if (!prevPeople.count(u)) in.push_back(u);
            for (const std::string& u : prevPeople) if (!cur.count(u)) outp.push_back(u);
            auto announce = [&](const std::vector<std::string>& ids, const char* what) {
                if (ids.empty()) return;
                if (ids.size() > 2) say(std::to_string(ids.size()) + " people " + what);
                else for (const std::string& u : ids) say(nameOf(u) + " " + what);
            };
            announce(in, "joined");
            announce(outp, "left");
        }
        prevPeople = cur;
    } else if (ci.state == voice::CallState::Failed) {
        if (!failShown) { failShown = true; wasActive = false; if (nCall.load()) say("Call failed: " + (ci.error.empty() ? std::string("unknown error") : ci.error), true); }
    } else if (ci.state == voice::CallState::Idle && wasActive) {              // the server closed it
        wasActive = false;
        DV_LOG("call: ended by the server");
        if (nCall.load()) say("The call ended");
    }
}

// The "message received" chime: a tiny effect stream of its own (24 kHz mono, about 16 KB of ring) that exists for under a second.
// Works outside calls too (the standing connection only needs the AudioBridge module, which is loaded in every game).
void Session::Impl::serviceSound(int64_t now) {
    if (soundStream && now >= soundEnd) { AB_Audio_DestroyStream((AB_Stream)soundStream); soundStream = 0; }
    if (!soundReq.exchange(false)) return;
    if (soundStream || !deps.needAudioBridge || !AB_IsAvailable()) return;       // one chime at a time; no module: no sound
    AB_StreamConfig cfg;
    AB_StreamConfig_Default(&cfg);
    cfg.sample_rate = 24000;
    cfg.channels = 1;
    cfg.kind = AB_STREAM_EFFECT;
    cfg.buffer_ms = 300;
    cfg.prebuffer_ms = 20;
    cfg.route = AB_ROUTE_BOTH;
    cfg.volume = 1.0f;
    cfg.duck_for_voice = 0;
    AB_Stream st = 0;
    if (!AB_Succeeded(AB_Audio_CreateStream(&cfg, &st))) { DV_LOG("chime: no stream"); return; }
    const std::vector<int16_t> pcm = notify::makeChime(24000, nVolume.load());
    uint32_t took = 0;
    AB_Audio_Submit(st, pcm.data(), (uint32_t)pcm.size(), &took);
    soundStream = (uint64_t)st;
    soundEnd = now + 900;
}

std::string Session::Impl::overlayText() {
    std::shared_ptr<voice::VoiceClient> v;
    { std::lock_guard<std::mutex> l(mu); v = vc; }
    if (v) {
        const voice::CallInfo ci = v->info();
        const std::string where = text::clip(text::displayText(joinTarget.label), 22);
        if (ci.state == voice::CallState::Active) {
            std::string t = "Call: " + where + " | " + std::to_string(ci.participants.size()) + " in call | ";
            t += ci.deafened ? "deafened" : ci.muted ? "mic muted" : "mic on";
            return t + " | " + text::clock(ci.seconds);
        }
        if (ci.state == voice::CallState::Failed) return "Call failed";
        return "Joining " + where + "...";
    }
    const unsigned n = recent.unread();
    if (!(g && ready)) return n ? "Discord: " + std::to_string(n) + " new (connecting)" : std::string("Discord: connecting...");
    return n == 0 ? std::string("Discord: no new messages") : "Discord: " + std::to_string(n) + (n == 1 ? " new message" : " new messages");
}

void Session::Impl::stopOverlay() {
    if (overlayOn) notify::overlay::clear();
    overlayOn = false;
    lastOverlay.clear();
}

// At most once a second, and only when the text changed (the module redraws on every update).
void Session::Impl::serviceOverlay(int64_t now) {
    if (!nOverlay.load()) { stopOverlay(); return; }
    if (now < nextOverlay) return;
    nextOverlay = now + 1000;
    const std::string t = overlayText();
    if (overlayOn && t == lastOverlay) return;
    notify::overlay::set(t);
    overlayOn = true;
    lastOverlay = t;
}

void Session::Impl::loadMuted() {
    if (deps.mutedPath.empty()) return;
    FILE* f = std::fopen(deps.mutedPath.c_str(), "rb");
    if (!f) return;
    char line[96];
    std::lock_guard<std::mutex> l(muteMu);
    while (std::fgets(line, sizeof(line), f) && muted.size() < 200) {
        std::string k = line;
        while (!k.empty() && (k.back() == '\n' || k.back() == '\r' || k.back() == ' ')) k.pop_back();
        if (k.size() >= 2 && (k[0] == 'g' || k[0] == 'c') && djson::isSafeId(k.substr(1))) muted.insert(k);
    }
    std::fclose(f);
}

void Session::mute(const std::string& key) {
    if (key.size() < 2 || !djson::isSafeId(key.substr(1))) return;
    {
        std::lock_guard<std::mutex> l(p_->muteMu);
        if (p_->muted.size() >= 200 || !p_->muted.insert(key).second) return;
    }
    DV_LOG("muted a source (%s)", key[0] == 'g' ? "server" : "DM");
    if (p_->deps.mutedPath.empty()) return;
    if (FILE* f = std::fopen(p_->deps.mutedPath.c_str(), "ab")) { std::fputs((key + "\n").c_str(), f); std::fclose(f); }
}

void Session::unmuteAll() {
    {
        std::lock_guard<std::mutex> l(p_->muteMu);
        p_->muted.clear();
    }
    if (!p_->deps.mutedPath.empty()) std::remove(p_->deps.mutedPath.c_str());
    DV_LOG("all muted sources cleared");
}

size_t Session::mutedCount() { std::lock_guard<std::mutex> l(p_->muteMu); return p_->muted.size(); }

std::string Session::reply(const std::string& channelId, const std::string& text) {
    if (channelId.empty() || text.empty()) return "Nothing to reply to";
    {
        std::lock_guard<std::mutex> l(p_->mu);
        if (!p_->alive) return "Message notifications are off";
    }
    std::lock_guard<std::mutex> l(p_->replyMu);
    if (p_->replies.size() >= 4) return "Wait a moment";
    p_->replies.push_back({channelId, text});
    return std::string();
}

// One reply per loop turn (the HTTP request blocks this thread for a second at most; the game never waits for it).
void Session::Impl::serviceReplies() {
    std::pair<std::string, std::string> r;
    {
        std::lock_guard<std::mutex> l(replyMu);
        if (replies.empty()) return;
        r = replies.front();
        replies.erase(replies.begin());
    }
    std::string err;
    if (id.token.empty() && deps.identity && !deps.identity(id, err)) { say("Reply failed: not signed in", true); return; }
    const std::string res = deps.sendMessage ? deps.sendMessage(id.token, r.first, r.second) : std::string("not available");
    DV_LOG("reply to channel %s: %s", shortId(r.first).c_str(), res.empty() ? "sent" : res.c_str());
    say(res.empty() ? "Reply sent: " + text::clip(text::displayText(r.second), 40) : "Reply failed: " + res, !res.empty());
}

std::vector<notify::Recent::Item> Session::recentMessages(bool markSeen) {
    std::vector<notify::Recent::Item> v = p_->recent.items();
    if (markSeen) p_->recent.markSeen();
    return v;
}

void Session::Impl::connectGateway(const Settings& s) {
    standStarted = nettime::nowMs();
    g.reset(new Gw());
    g->ws = deps.makeGatewaySocket();
    g->skim.reset(new skim::SkimTransport(*g->ws));
    g->skim->setEventHandler([this](const skim::Message& m) { onSkimEvent(m); });
    discord::GatewayCallbacks cb;
    cb.on_dispatch = [this](const std::string& ev, djson::View d) { onDispatch(ev, d); };
    cb.on_state = [](discord::GatewayState st) { DV_LOG("gateway: state %d", (int)st); };
    cb.on_closed = [this](int code, bool willReconnect) {
        DV_LOG("gateway: closed, code %d%s", code, willReconnect ? " (reconnecting)" : "");
        if (!willReconnect) fatal = true;
    };
    cb.on_log = [](const std::string& m) { DV_LOG("gateway: %s", m.c_str()); };
    g->gw.reset(new discord::Gateway(*g->skim, cb));
    discord::GatewayConfig gc;
    gc.token = id.token;
    gc.identify_extra_json = discord::identifyExtra(s.consoleIcon, "xbox", discord::normalizeStatus(s.status), std::string());
    fatal = false; ready = false;
    g->gw->connect(gc);
}

void Session::Impl::teardownGateway() {
    if (g && g->gw) g->gw->disconnect();
    g.reset();
    { std::lock_guard<std::mutex> l(outMu); out.clear(); }
    { std::lock_guard<std::mutex> l(mu); selfId.clear(); ready = false; }
    dcu::secureZero(id.token);
    id = library::Identity();
}

void Session::Impl::doLeave() {
    std::shared_ptr<voice::VoiceClient> v;
    { std::lock_guard<std::mutex> l(mu); v = vc; vc.reset(); }
    if (v) { v->leave(); flushOut(); if (g && g->gw) g->gw->tick((uint64_t)nettime::nowMs()); }   // op 4 "leave" goes out before anything closes
    if (wasActive) { wasActive = false; DV_LOG("call: left"); if (nCall.load()) say("Left " + joinTarget.label); }
    std::weak_ptr<voice::VoiceClient> gone = v;
    v.reset();
    audio.reset();                                        // stops the audio pump: nothing touches the Engine's buffers from here on
    // Give the Engine's big buffers back (DCU_VOICE_LEAN) -- only if the VoiceClient (and its media thread) is really gone.
    if (gone.expired()) voice::Engine::instance().release();
    joining = false;
}

void Session::Impl::createVoice() {
    voice::VoiceHooks h;
    h.sendGateway = [this](const std::string& s) { std::lock_guard<std::mutex> l(outMu); if (out.size() < 32) out.push_back(s); };
    h.selfUserId = [this] { std::lock_guard<std::mutex> l(mu); return selfId; };
    h.makeTransport = deps.makeVoiceSocket;
    h.makeUdp = deps.makeUdp;
    h.nowMs = [] { return (int64_t)nettime::nowMs(); };
    h.log = [](const std::string& s) { DV_LOG("%s", s.c_str()); };
    wasActive = false; failShown = false; prevPeople.clear();
    audio = deps.makeAudio(joinSettings);
    auto v = std::make_shared<voice::VoiceClient>(h);
    v->setDevice(audio.get());
    v->setVideoEnabled(false);                    // voice only: no video is asked for, decoded or sent
    v->setBadNetwork(joinSettings.badNetwork);
    voice::Engine& e = voice::Engine::instance();
    e.setEchoCancel(joinSettings.echoCancel);
    e.setMicGainPercent(joinSettings.micGain);
    e.setMicGatePeak(micGatePeak(joinSettings.micGateDb));
    e.setMicMaxBacklogMs(joinSettings.micMaxDelayMs);
    e.setMasterVolumePercent(joinSettings.outVolume);
    for (const Person& p : joinTarget.people) if (!p.name.empty()) { std::lock_guard<std::mutex> l(mu); if (names.size() < kMaxNames) names[p.id] = p.name; }
    v->join(joinTarget.guildId, joinTarget.channelId);
    if (joinSettings.muteOnJoin) v->setMuted(true);
    { std::lock_guard<std::mutex> l(mu); vc = v; phase = CallPhase::Joining; cachedAt = -1000; }
    if (joinTarget.guildId.empty() && joinSettings.ringDm && deps.ringDm) deps.ringDm(id.token, joinTarget.channelId);   // DiiscordU's "Call" does the same
    DV_LOG("session: joining %s", joinTarget.guildId.empty() ? "a DM call" : "a server voice channel");
}

void Session::Impl::startJoin(const Target& t, const Settings& s) {
    doLeave();
    joinTarget = t;
    joinSettings = s;
    DV_LOG("call: joining %s", t.guildId.empty() ? "a DM" : "a server channel");
    lastStats = voice::Engine::Stats{};        // the engine restarts its counters with every call
    nextStats = nettime::nowMs() + 5000;
    joining = true;
    joinStarted = nettime::nowMs();
    idleSince = 0;
    if (!g) {
        std::string err;
        if (id.token.empty() && !deps.identity(id, err)) { joining = false; fail(err); return; }
        connectGateway(s);
    }
    std::lock_guard<std::mutex> l(mu);
    phase = CallPhase::Connecting;
    error.clear();
}

void Session::Impl::run() {
    for (;;) {
        Cmd c; Target t; Settings s; bool stop;
        { std::lock_guard<std::mutex> l(mu); c = cmd; cmd = Cmd::None; t = target; s = settings; stop = stopAll; }
        if (stop) break;
        if (c == Cmd::Leave) { doLeave(); std::lock_guard<std::mutex> l(mu); phase = CallPhase::Idle; error.clear(); cachedAt = -1000; }
        if (c == Cmd::Join) startJoin(t, s);

        const int64_t now = nettime::nowMs();
        if (!standInit) { standInit = true; nextStand = now + kStandDelayMs; }
        if (standRetry.exchange(false)) { standFails = 0; nextStand = now + 5000; }
        // Message notifications: keep the gateway open (sign in again, with a back-off, if it is not).
        if (standing.load() && !g && !joining && standFails < kMaxStandFails && now >= nextStand) {
            std::string err;
            if (id.token.empty() && !deps.identity(id, err)) {
                standFails++; nextStand = now + kStandRetryMs;
                DV_LOG("notifications: no saved login (%s), try %d of %d", err.c_str(), standFails, kMaxStandFails);
            } else {
                DV_LOG("notifications: opening the gateway");
                connectGateway(s);
            }
        }
        if (g && g->gw) {
            flushOut();
            g->gw->tick((uint64_t)now);
            if (fatal) {
                const bool wasCall = joining || vc;
                fatal = false; joining = false; doLeave(); teardownGateway();
                standFails = kMaxStandFails;                      // do not hammer Discord with a login it refused (the menu resets this)
                if (wasCall || !standing.load()) fail("Discord refused the login: sign in again in DiiscordU");
                else DV_LOG("notifications: Discord refused the login; message notifications are off until you change the setting");
            }
        }
        if (joining && g && g->gw) {
            if (g->gw->state() == discord::GatewayState::Ready && ready) { joining = false; createVoice(); }
            else if (now - joinStarted > kGatewayWaitMs) { joining = false; doLeave(); teardownGateway(); fail("Can't reach Discord"); }
        }
        if (g && g->gw && ready && standFails) standFails = 0;
        if (!joining && g && !ready && standing.load() && !vc && now - standStarted > 60000) {      // standing connection that never got READY
            teardownGateway(); standFails++; nextStand = now + kStandRetryMs;
            DV_LOG("notifications: Discord did not answer, try %d of %d", standFails, kMaxStandFails);
        }
        nq.pump(now, [this](const std::string& t, bool e) { if (deps.notify) deps.notify(t, e); });
        if (now >= nextPoll) { nextPoll = now + 500; pollCall(now); }
        serviceSound(now);
        serviceReplies();
        serviceOverlay(now);
        // after a call (or a failure): close the connection once nobody needs it, and let the worker end
        const bool stand = standing.load() && standFails < kMaxStandFails;
        bool idle;
        int idleMs;
        {
            std::lock_guard<std::mutex> l(mu);
            idle = !vc && !joining && cmd == Cmd::None;
            idleMs = settings.idleGatewaySec * 1000;
        }
        if (idle && g && !stand) {
            if (idleSince == 0) idleSince = now;
            else if (now - idleSince > idleMs) { teardownGateway(); idleSince = 0; }
        } else idleSince = 0;
        if (idle && !g && !stand) {
            stopOverlay();
            std::lock_guard<std::mutex> l(mu);
            if (cmd == Cmd::None) { alive = false; return; }                // nothing left: the thread ends (join() starts a new one)
        }
        nettime::sleepMs(kLoopMs);
    }
    doLeave();
    teardownGateway();
    stopOverlay();
    if (soundStream) { AB_Audio_DestroyStream((AB_Stream)soundStream); soundStream = 0; }
    std::lock_guard<std::mutex> l(mu);
    alive = false;
}

} // namespace dv
