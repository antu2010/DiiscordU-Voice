// dv_ui.cpp -- see dv_ui.h. WUPS configuration API (WUPS >= 0.8), used the way Ufin-BGM's bgm_ui.cpp uses it.
//
// Menu memory: the menu is built when it is opened and freed when it closes. It has a FIXED number of items whatever the
// size of your Discord account: the servers, channels, DMs and call participants are each ONE line you step through with
// Left/Right (the Ufin-BGM song-list method), and every list behind them is fetched only when its line is first reached.
#include "dv_ui.h"
#include "dv_notify.h"
#include "net/net_time.h"

#include <wups.h>
#include <wups/config/WUPSConfigCategory.h>
#include <wups/config/WUPSConfigItemBoolean.h>
#include <wups/config/WUPSConfigItemIntegerRange.h>
#include <wups/config/WUPSConfigItemMultipleValues.h>
#include <wups/config/WUPSConfigItemStub.h>
#include <wups/config_api.h>

#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include "../../audiobridge/core/ab_sdlog.h"
#include "dv_browser.h"
#include "dv_config.h"
#include "dv_library.h"
#include "dv_log.h"
#include "dv_menu_line.h"
#include "dv_paths.h"
#include "dv_session.h"
#include "dv_text.h"

namespace dv {

namespace {

using VP = WUPSConfigItemMultipleValues::ValuePair;
const VP kRouteChoices[] = {{3, "TV and GamePad"}, {1, "TV only"}, {2, "GamePad only"}};
const VP kStatusChoices[] = {{0, "Online"}, {1, "Invisible"}, {2, "Do Not Disturb"}};
const VP kNotifyChoices[] = {{0, "Off"}, {1, "DMs and calls"}, {2, "DMs, calls and mentions"}};

// Quick replies (Latest messages page). The change callbacks are plain function pointers, so what they need lives here, while the menu is open.
constexpr const char* kRepliesPath = DV_SD_ROOT "/diiscordu_voice_replies.txt";
constexpr const char* kDefaultReplies = "# Quick replies for the Latest messages page: one per line, up to 8 (edit this file on your PC).\n# Plain text only; emoji work when sent but the Wii U menu cannot draw them.\nok\nbrb\nyes\nno\nin a game, will reply later\nlol\n";
std::vector<std::string> g_replies;
std::string g_replyChan[notify::Recent::kMax], g_replyMute[notify::Recent::kMax], g_replyLabel[notify::Recent::kMax];
constexpr uint32_t kPickMute = 100, kPickJoin = 101;
uint32_t g_replyPick[notify::Recent::kMax] = {};

std::vector<std::string> loadReplies() {
    std::string text;
    if (FILE* f = std::fopen(kRepliesPath, "rb")) {
        char buf[512];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0 && text.size() < 4096) text.append(buf, n);
        std::fclose(f);
    } else if (FILE* w = std::fopen(kRepliesPath, "wb")) {                // first time: leave an example file to edit
        std::fputs(kDefaultReplies, w);
        std::fclose(w);
        text = kDefaultReplies;
    } else {
        text = kDefaultReplies;
    }
    std::vector<std::string> r = notify::parseReplies(text);
    if (r.empty()) r = notify::parseReplies(kDefaultReplies);
    return r;
}

// A long help text on ONE line that scrolls (the plain text items of the menu cannot scroll).
void addHelp(WUPSConfigCategoryHandle h, const std::string& text) {
    if (menu::Line* l = menu::newLine()) {
        const std::string t = text;
        l->text = [t](bool) { return text::marquee(text::displayText(t), 36, menu::nowMs()); };
        menu::addLine(h, "Help", l);
    }
}

// One line of the Latest messages page: the message (scrolls when it is long); Left/Right chooses what to do with it.
struct ReplyChoice { std::string label; uint32_t pick; };
std::vector<ReplyChoice> g_choices[notify::Recent::kMax];
size_t g_sel[notify::Recent::kMax] = {};
std::string g_msgText[notify::Recent::kMax];

Settings g_edit;                 // the values being edited while the menu is open
bool g_dirty = false;
Browser* g_browser = nullptr;    // lives while the menu is open

void changed() {
    sanitize(g_edit);
    library::setPreferredAccount(g_edit.account);     // the picker and the call use it at once; the file is written when the menu closes
    Session::instance().applySettings(g_edit);
    g_dirty = true;
}

Pad toPad(const WUPSConfigSimplePadData& in) {
    Pad p;
    auto map = [&](WUPS_CONFIG_SIMPLE_INPUT w, uint32_t b) {
        if (menu::has(in.buttons_d, w)) p.down |= b;
        if (menu::has(in.buttons_h, w)) p.held |= b;
    };
    map(WUPS_CONFIG_BUTTON_A, btn::A);
    map(WUPS_CONFIG_BUTTON_X, btn::X);       map(WUPS_CONFIG_BUTTON_Y, btn::Y);
    map(WUPS_CONFIG_BUTTON_L, btn::L);       map(WUPS_CONFIG_BUTTON_R, btn::R);
    map(WUPS_CONFIG_BUTTON_LEFT, btn::LEFT); map(WUPS_CONFIG_BUTTON_RIGHT, btn::RIGHT);
    map(WUPS_CONFIG_BUTTON_MINUS, btn::MINUS);
    return p;
}

std::string statusText() {
    const CallView v = Session::instance().view();
    switch (v.phase) {
        case CallPhase::Idle: return "Not in a call";
        case CallPhase::Connecting: return "Connecting to Discord...";
        case CallPhase::Joining: return "Joining " + v.label + "...";
        case CallPhase::Failed: return v.error.empty() ? "The call failed" : v.error;
        case CallPhase::Active: {
            std::string s = v.label + "  " + text::clock(v.seconds);
            if (v.muted) s += "  (muted)";
            if (v.deafened) s += "  (deaf)";
            if (!v.micWorking) s += "  listen only";
            return s;
        }
    }
    return "";
}

Backend makeBackend() {
    Backend b;
    b.overview = [](library::Overview& o, std::string& e, bool force) { return library::loadOverview(o, e, force); };
    b.channels = [](const std::string& id, std::vector<VoiceChannel>& v, std::string& e) { return library::loadVoiceChannels(id, v, e); };
    b.join = [](const Target& t) { return Session::instance().join(t, g_edit); };
    b.leave = [] { Session::instance().leave(); };
    b.toggleMute = [] { const CallView v = Session::instance().view(); if (v.phase == CallPhase::Active) Session::instance().setMuted(!v.muted); };
    return b;
}

// ---- the "Pick a voice channel" screen: three lines + a hint

void addPicker(WUPSConfigCategory& root) {
    delete g_browser;
    g_browser = new (std::nothrow) Browser(makeBackend());
    if (!g_browser) return;
    WUPSConfigCategory cat = WUPSConfigCategory::Create("Pick a voice channel");
    const WUPSConfigCategoryHandle h = cat.getHandle();
    if (menu::Line* l = menu::newLine()) {
        l->text = [](bool) { return text::marquee(text::displayText(g_browser->libraryText()), 36, menu::nowMs()); };
        l->input = [](const WUPSConfigSimplePadData& in) { g_browser->libraryInput(toPad(in)); };
        menu::addLine(h, "Library", l);
    }
    if (menu::Line* l = menu::newLine()) {
        l->text = [](bool hl) { return g_browser->placeText(hl, menu::nowMs()); };
        l->input = [](const WUPSConfigSimplePadData& in) { g_browser->placeInput(toPad(in)); };
        l->selected = [](bool) { g_browser->leftLine(); };
        menu::addLine(h, "Server", l);
    }
    if (menu::Line* l = menu::newLine()) {
        l->text = [](bool hl) { return g_browser->channelText(hl, menu::nowMs()); };
        l->input = [](const WUPSConfigSimplePadData& in) { g_browser->channelInput(toPad(in)); };
        l->selected = [](bool) { g_browser->leftLine(); };
        menu::addLine(h, "Voice channel", l);
    }
    addHelp(h, "Left/Right: browse (L/R: jump). Server: A opens it. Voice channel: A joins, X mutes, Y leaves. Library: Y refreshes. Voice plays inside a game, not in the Wii U Menu");
    root.add(std::move(cat));
}

// ---- the call controls

std::string bar(int level, int width) {
    const int n = level <= 0 ? 0 : level >= 100 ? width : (level * width + 50) / 100;
    return "[" + std::string((size_t)n, '=') + std::string((size_t)(width - n), '.') + "]";
}

int g_person = 0, g_pDir = 0, g_pFrames = 0;

void addCall(WUPSConfigCategory& root) {
    WUPSConfigCategory cat = WUPSConfigCategory::Create("In the call");
    const WUPSConfigCategoryHandle h = cat.getHandle();
    g_person = g_pDir = g_pFrames = 0;
    auto toggle = [](bool deaf) {
        return [deaf](const WUPSConfigSimplePadData& in) {
            if (!(menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_A) || menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_LEFT) || menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_RIGHT))) return;
            const CallView v = Session::instance().view();
            if (v.phase != CallPhase::Active) return;
            if (deaf) Session::instance().setDeafened(!v.deafened); else Session::instance().setMuted(!v.muted);
        };
    };
    if (menu::Line* l = menu::newLine()) {
        l->text = [](bool) { const CallView v = Session::instance().view(); return v.phase != CallPhase::Active ? std::string("-") : (v.muted ? "ON  (A: unmute)" : "off (A: mute)"); };
        l->input = toggle(false);
        menu::addLine(h, "Mute microphone", l);
    }
    if (menu::Line* l = menu::newLine()) {
        l->text = [](bool) { const CallView v = Session::instance().view(); return v.phase != CallPhase::Active ? std::string("-") : (v.deafened ? "ON  (A: undeafen)" : "off (A: deafen)"); };
        l->input = toggle(true);
        menu::addLine(h, "Deafen", l);
    }
    if (menu::Line* l = menu::newLine()) {
        l->text = [](bool) {
            const CallView v = Session::instance().view();
            if (v.phase != CallPhase::Active) return std::string("-");
            if (!v.micWorking) return std::string("no microphone: listen only");
            return bar(v.micLevel, 20);
        };
        menu::addLine(h, "Microphone level", l);
    }
    if (menu::Line* l = menu::newLine()) {
        l->text = [](bool hl) {
            const CallView v = Session::instance().view();
            if (v.phase != CallPhase::Active) return std::string("-");
            if (v.people.empty()) return std::string("Nobody yet");
            const int i = g_person < (int)v.people.size() ? g_person : 0;
            const PersonView& p = v.people[(size_t)i];
            std::string s = p.name;
            if (p.speaking) s += " *";
            if (p.mutedForMe) s += " [muted]"; else if (p.percent != 100) s += " " + std::to_string(p.percent) + "%";
            return text::scrollLine(i, (int)v.people.size(), s, hl, menu::nowMs());
        };
        l->input = [](const WUPSConfigSimplePadData& in) {
            const CallView v = Session::instance().view();
            const int n = (int)v.people.size();
            if (v.phase != CallPhase::Active || n == 0) return;
            const int dir = menu::has(in.buttons_h, WUPS_CONFIG_BUTTON_LEFT) ? -1 : (menu::has(in.buttons_h, WUPS_CONFIG_BUTTON_RIGHT) ? 1 : 0);
            if (dir != g_pDir) { g_pDir = dir; g_pFrames = 0; }
            if (dir) { g_pFrames++; if (text::repeatStep(g_pFrames)) g_person = text::stepIndex(g_person, dir, n); }
            if (g_person >= n) g_person = 0;
            const PersonView& p = v.people[(size_t)g_person];
            if (p.self) return;                                        // your own volume is the microphone, not this
            int pct = p.percent;
            bool mute = p.mutedForMe;
            if (menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_A)) mute = !mute;
            else if (menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_X)) pct = pct > 0 ? pct - 10 : 0;
            else if (menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_Y)) pct = pct < 200 ? pct + 10 : 200;
            else return;
            Session::instance().setPersonGain(p.userId, pct, mute);
        };
        l->selected = [](bool) { g_pDir = 0; g_pFrames = 0; };
        menu::addLine(h, "People", l);
    }
    addHelp(h, "People: Left/Right pick someone, A mutes them for you, X/Y their volume -/+ (this is only for you)");
    if (menu::Line* l = menu::newLine()) {
        l->text = [](bool hl) { const CallView v = Session::instance().view(); return v.phase == CallPhase::Idle ? std::string("-") : (hl ? "Press A to leave" : "A: leave"); };
        l->input = [](const WUPSConfigSimplePadData& in) { if (menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_A)) Session::instance().leave(); };
        menu::addLine(h, "Leave the call", l);
    }
    root.add(std::move(cat));
}

// ---- the account line: DiiscordU's saved accounts, loaded only when the line is first highlighted

struct AccountState { bool loaded = false; std::vector<std::string> names; int idx = 0; int dir = 0, frames = 0; } g_acc;

void addAccount(WUPSConfigCategory& cat) {
    g_acc = AccountState();
    menu::Line* l = menu::newLine();
    if (!l) return;
    l->text = [](bool hl) {
        if (!g_acc.loaded) return g_edit.account.empty() ? std::string("DiiscordU's last account") : g_edit.account;
        if (g_acc.names.empty()) return std::string("Open DiiscordU once and sign in");
        const std::string n = g_acc.idx == 0 ? "DiiscordU's last account" : g_acc.names[(size_t)g_acc.idx - 1];
        return text::scrollLine(g_acc.idx, (int)g_acc.names.size() + 1, n, hl, menu::nowMs());
    };
    l->input = [](const WUPSConfigSimplePadData& in) {
        if (!g_acc.loaded) {
            g_acc.loaded = true;
            g_acc.names = library::accountNames();
            for (size_t i = 0; i < g_acc.names.size(); i++) if (g_acc.names[i] == g_edit.account) g_acc.idx = (int)i + 1;
        }
        const int n = (int)g_acc.names.size() + 1;
        const int dir = menu::has(in.buttons_h, WUPS_CONFIG_BUTTON_LEFT) ? -1 : (menu::has(in.buttons_h, WUPS_CONFIG_BUTTON_RIGHT) ? 1 : 0);
        if (dir != g_acc.dir) { g_acc.dir = dir; g_acc.frames = 0; }
        if (!dir || g_acc.names.empty()) return;
        g_acc.frames++;
        if (!text::repeatStep(g_acc.frames)) return;
        g_acc.idx = text::stepIndex(g_acc.idx, dir, n);
        g_edit.account = g_acc.idx == 0 ? std::string() : g_acc.names[(size_t)g_acc.idx - 1];
        library::clearCache();                                   // another account: other servers
        changed();
    };
    menu::addLine(cat.getHandle(), "Account", l);
}

WUPSConfigAPICallbackStatus onMenuOpened(WUPSConfigCategoryHandle rootHandle) {
    try {
        loadSettings(kPluginSettingsPath, g_edit);
        library::setPreferredAccount(g_edit.account);
        g_dirty = false;
        WUPSConfigCategory root(rootHandle);

        if (menu::Line* l = menu::newLine()) {
            l->text = [](bool) { return text::marquee(text::displayText(statusText()), 36, menu::nowMs()); };
            menu::addLine(root.getHandle(), "Status", l);
        }
        addPicker(root);
        addCall(root);

        auto sound = WUPSConfigCategory::Create("Sound");
        sound.add(WUPSConfigItemIntegerRange::Create("micgain", "Microphone volume (%)", 100, g_edit.micGain, 0, 400,
                  [](ConfigItemIntegerRange*, int v) { g_edit.micGain = v; changed(); }));
        sound.add(WUPSConfigItemIntegerRange::Create("micgate", "Mic gate (dB): lower = hears quiet speech, -80 = off", -45, g_edit.micGateDb, -80, -20,
                  [](ConfigItemIntegerRange*, int v) { g_edit.micGateDb = v; changed(); }));
        sound.add(WUPSConfigItemIntegerRange::Create("micdelay", "Max mic delay (ms): lower = less lag, may skip when the game is busy", 100, g_edit.micMaxDelayMs, 60, 300,
                  [](ConfigItemIntegerRange*, int v) { g_edit.micMaxDelayMs = v; changed(); }));
        sound.add(WUPSConfigItemIntegerRange::Create("outvol", "Call volume (%)", 100, g_edit.outVolume, 0, 300,
                  [](ConfigItemIntegerRange*, int v) { g_edit.outVolume = v; changed(); }));
        sound.add(WUPSConfigItemBoolean::Create("echo", "Echo cancellation", true, g_edit.echoCancel,
                  [](ConfigItemBoolean*, bool v) { g_edit.echoCancel = v; changed(); }));
        sound.add(WUPSConfigItemBoolean::Create("mutejoin", "Join with the microphone muted", false, g_edit.muteOnJoin,
                  [](ConfigItemBoolean*, bool v) { g_edit.muteOnJoin = v; changed(); }));
        sound.add(WUPSConfigItemMultipleValues::CreateFromValue("route", "Play the call on (next call)", 3, g_edit.route,
                  std::span<const VP>(kRouteChoices), [](ConfigItemMultipleValues*, uint32_t v) { g_edit.route = (int)v; changed(); }));
        root.add(std::move(sound));

        auto notes = WUPSConfigCategory::Create("Notifications");
        notes.add(WUPSConfigItemMultipleValues::CreateFromValue("notifymsg", "Message notifications", 0, g_edit.notifyMessages,
                  std::span<const VP>(kNotifyChoices), [](ConfigItemMultipleValues*, uint32_t v) { g_edit.notifyMessages = (int)v; changed(); }));
        notes.add(WUPSConfigItemBoolean::Create("notifytext", "Show the start of the message", true, g_edit.notifyPreview,
                  [](ConfigItemBoolean*, bool v) { g_edit.notifyPreview = v; changed(); }));
        notes.add(WUPSConfigItemBoolean::Create("notifycall", "Call notifications (joined, left, who comes and goes)", true, g_edit.notifyCall,
                  [](ConfigItemBoolean*, bool v) { g_edit.notifyCall = v; changed(); }));
        notes.add(WUPSConfigItemBoolean::Create("notifyevery", "Count @everyone / @here as a mention", false, g_edit.notifyEveryone,
                  [](ConfigItemBoolean*, bool v) { g_edit.notifyEveryone = v; changed(); }));
        notes.add(WUPSConfigItemBoolean::Create("quietcall", "Quiet in a call (no popup or sound for messages)", true, g_edit.quietInCall,
                  [](ConfigItemBoolean*, bool v) { g_edit.quietInCall = v; changed(); }));
        notes.add(WUPSConfigItemBoolean::Create("notifytoast", "Show a popup for messages", true, g_edit.notifyToast,
                  [](ConfigItemBoolean*, bool v) { g_edit.notifyToast = v; changed(); }));
        notes.add(WUPSConfigItemBoolean::Create("notifysound", "Play a sound for messages and calls (even without the popup)", true, g_edit.notifySound,
                  [](ConfigItemBoolean*, bool v) { g_edit.notifySound = v; changed(); }));
        notes.add(WUPSConfigItemIntegerRange::Create("soundvol", "Notification sound volume (%)", 70, g_edit.soundVolume, 0, 100,
                  [](ConfigItemIntegerRange*, int v) { g_edit.soundVolume = v; changed(); }));
        notes.add(WUPSConfigItemBoolean::Create("overlay", "Permanent status popup (call info, unread messages)", false, g_edit.overlay,
                  [](ConfigItemBoolean*, bool v) { g_edit.overlay = v; changed(); }));
        if (menu::Line* l = menu::newLine()) {
            l->text = [](bool hl) {
                const size_t m = Session::instance().mutedCount();
                if (m == 0) return std::string("none");
                return std::to_string(m) + (hl ? " - press A to unmute all" : "");
            };
            l->input = [](const WUPSConfigSimplePadData& in) {
                if (menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_A)) Session::instance().unmuteAll();
            };
            menu::addLine(notes.getHandle(), "Muted sources", l);
        }
        addHelp(notes.getHandle(), "The status popup shows while in a call or with message notifications on. Needs the NotificationModule. Message notifications keep Discord connected during games and use extra RAM; Off = none");
        root.add(std::move(notes));

        auto latest = WUPSConfigCategory::Create("Latest messages");
        {
            const auto items = Session::instance().recentMessages(true);      // opening the page marks them as read
            const int64_t now = nettime::nowMs();
            if (items.empty()) {
                addHelp(latest.getHandle(), "Nothing yet. Turn on message notifications; this list only fills while a game is running");
            }
            g_replies = loadReplies();
            size_t n = 0;
            for (const auto& it : items) {
                const std::string name = "[" + notify::ageText(now - it.atMs) + "]";
                if (it.channelId.empty() || n >= notify::Recent::kMax) {
                    if (menu::Line* l = menu::newLine()) { const std::string t = it.text; l->text = [t](bool) { return text::marquee(text::displayText(t), 36, menu::nowMs()); }; menu::addLine(latest.getHandle(), name, l); }
                    continue;
                }
                g_replyChan[n] = it.channelId; g_replyMute[n] = it.muteKey; g_replyLabel[n] = it.label;
                g_replyPick[n] = 0; g_sel[n] = 0; g_msgText[n] = it.text;
                std::vector<ReplyChoice>& ch = g_choices[n];
                ch.clear();
                ch.push_back({"", 0});                                         // 0 = do nothing: the line shows the message
                if (it.call) ch.push_back({"Join the call", kPickJoin});
                else for (size_t i = 0; i < g_replies.size(); i++) ch.push_back({"Reply: " + g_replies[i], (uint32_t)(i + 1)});
                if (!it.muteKey.empty()) ch.push_back({"Mute this source", kPickMute});
                if (menu::Line* l = menu::newLine()) {
                    const size_t k = n;
                    l->text = [k](bool hl) {
                        const ReplyChoice& c = g_choices[k][g_sel[k]];
                        if (c.pick == 0) return text::marquee(text::displayText(g_msgText[k]), 36, menu::nowMs());
                        const std::string body = text::marquee(text::displayText(c.label), 26, menu::nowMs());
                        return hl ? "< " + body + " >" : "-> " + body;       // "->": chosen, goes out when the menu closes
                    };
                    l->input = [k](const WUPSConfigSimplePadData& in) {
                        const int d = menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_RIGHT) ? 1 : menu::has(in.buttons_d, WUPS_CONFIG_BUTTON_LEFT) ? -1 : 0;
                        // No wrap-around: one press of Left must never land on "Mute this source".
                        const int to = (int)g_sel[k] + d;
                        if (d && to >= 0 && to < (int)g_choices[k].size()) { g_sel[k] = (size_t)to; g_replyPick[k] = g_choices[k][g_sel[k]].pick; }
                    };
                    menu::addLine(latest.getHandle(), name, l);
                }
                n++;
            }
            if (!items.empty()) addHelp(latest.getHandle(), "Left/Right on a message: pick a reply, mute its source or join a call. It happens when you close this menu (lines marked ->). Replies: diiscordu_voice_replies.txt, muted: diiscordu_voice_muted.txt, both on the SD root");
        }
        root.add(std::move(latest));

        auto account = WUPSConfigCategory::Create("Account and privacy");
        addAccount(account);
        account.add(WUPSConfigItemMultipleValues::CreateFromValue("status", "Appear as (next call)", 0, g_edit.status,
                    std::span<const VP>(kStatusChoices), [](ConfigItemMultipleValues*, uint32_t v) { g_edit.status = (int)v; changed(); }));
        account.add(WUPSConfigItemBoolean::Create("icon", "Show the console icon (next call)", true, g_edit.consoleIcon,
                    [](ConfigItemBoolean*, bool v) { g_edit.consoleIcon = v; changed(); }));
        account.add(WUPSConfigItemBoolean::Create("ring", "Starting a DM call rings the other person", true, g_edit.ringDm,
                    [](ConfigItemBoolean*, bool v) { g_edit.ringDm = v; changed(); }));
        account.add(WUPSConfigItemStub::Create("Sign in with DiiscordU first: this plugin only reads its saved accounts"));
        root.add(std::move(account));

        auto more = WUPSConfigCategory::Create("More options");
        more.add(WUPSConfigItemBoolean::Create("badnet", "Bad connection mode (next call)", false, g_edit.badNetwork,
                 [](ConfigItemBoolean*, bool v) { g_edit.badNetwork = v; changed(); }));
        more.add(WUPSConfigItemIntegerRange::Create("idle", "Keep Discord connected after a call (s)", 30, g_edit.idleGatewaySec, 5, 300,
                 [](ConfigItemIntegerRange*, int v) { g_edit.idleGatewaySec = v; changed(); }));
        more.add(WUPSConfigItemBoolean::Create("pluginlog", "Write plugin log (diiscordu_voice_log.txt)", false, g_edit.writeLog,
                 [](ConfigItemBoolean*, bool v) { g_edit.writeLog = v; logfile::setEnabled(v); changed(); }));
        more.add(WUPSConfigItemBoolean::Create("sdlog", "Write the AudioBridge log", false, absl::fileExists(absl::kMarkerFile),
                 [](ConfigItemBoolean*, bool v) { if (!absl::setEnabled(v)) DV_LOG("could not change the log switch"); }));
        root.add(std::move(more));
    } catch (...) {
        return WUPSCONFIG_API_CALLBACK_RESULT_ERROR;
    }
    return WUPSCONFIG_API_CALLBACK_RESULT_SUCCESS;
}

void onMenuClosed() {
    for (size_t i = 0; i < notify::Recent::kMax; i++) {              // the chosen quick replies go out now
        const uint32_t pick = g_replyPick[i];
        g_replyPick[i] = 0;
        if (pick == 0 || g_replyChan[i].empty()) continue;
        std::string err;
        if (pick == kPickMute) {
            Session::instance().mute(g_replyMute[i]);
            notify::show("Muted. To undo, delete its line in diiscordu_voice_muted.txt", false);
        } else if (pick == kPickJoin) {
            Target t;
            t.channelId = g_replyChan[i];
            t.label = g_replyLabel[i].empty() ? std::string("Discord call") : g_replyLabel[i];
            err = Session::instance().join(t, g_edit);
        } else if (pick <= g_replies.size()) {
            err = Session::instance().reply(g_replyChan[i], g_replies[pick - 1]);
        }
        if (!err.empty()) notify::show(err, true);
    }
    delete g_browser;                 // the lists in it are not kept while the menu is closed (the library keeps its own small cache)
    g_browser = nullptr;
    g_acc = AccountState();
    if (!g_dirty) return;
    g_dirty = false;
    if (!saveSettings(kPluginSettingsPath, g_edit)) DV_LOG("could not save settings");
}

} // namespace

void initConfigMenu() {
    WUPSConfigAPIOptionsV1 options = {.name = "DiiscordU Voice"};
    if (WUPSConfigAPI_Init(options, onMenuOpened, onMenuClosed) != WUPSCONFIG_API_RESULT_SUCCESS)
        DV_LOG("config menu could not be registered");
}

} // namespace dv
