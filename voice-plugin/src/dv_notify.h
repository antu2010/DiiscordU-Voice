// dv_notify.h -- Aroma notifications (NotificationModule + libnotifications) for DMs, mentions, incoming calls and call events.
//
// RAM: this file adds a few KB (a queue of <= 4 short strings). The message notifications need the Discord gateway to stay connected
// while a game runs, which is the real cost (about 0.4 MB, see README) and is why the setting is OFF by default.
// Everything here is safe when the NotificationModule is not installed: show() then does nothing.
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace dv {
namespace notify {

void init();             // INITIALIZE_PLUGIN
void shutdown();         // DEINITIALIZE_PLUGIN
bool available();

using Sink = std::function<void(const std::string& text, bool error)>;
void setSink(Sink s);    // host tests: replaces the NotificationModule call
void show(const std::string& text, bool error = false);   // cleaned and clipped to one short line, then shown

// The text of a message notification. `mention`: a server message that mentions you (DMs say nothing extra).
//   preview:  "Alice: see you at 8"      / "Alice (mention): see you at 8"
//   no text:  "Alice sent a message"     / "Alice mentioned you"
std::string messageText(const std::string& name, const std::string& content, bool preview, bool mention);

// Discord message text -> readable text: <@id> / <@!id> become "@name" (names from the message's own mention list, "@user" if unknown),
// <@&id> "@role", <#id> "#channel", <:name:id> and <a:name:id> ":name:", <t:unix[:style]> "(time)". Anything else is left as it is.
std::string cleanContent(const std::string& content, const std::vector<std::pair<std::string, std::string>>& mentions);

// "now", "42s", "7m", "3h": how long ago something happened (for the Latest messages page).
std::string ageText(int64_t ms);

// A short two-note chime (mono, `rate` Hz, 16-bit) for the "message received" sound: about 0.25 s, fades out, no clipping.
std::vector<int16_t> makeChime(int rate, int volumePercent = 70);

// The quick-reply list (one reply per line of a text file; blank lines and lines starting with # are skipped; at most 8, each 1..120 bytes).
std::vector<std::string> parseReplies(const std::string& fileText);

// The last few messages for the "Latest messages" menu page. Thread safe (the worker writes, the menu thread reads). A few hundred bytes.
class Recent {
public:
    static constexpr size_t kMax = 6;
    struct Item { std::string text; int64_t atMs; std::string channelId, muteKey, label; bool call = false; };
    void add(const std::string& text, int64_t nowMs, const std::string& channelId = std::string(), const std::string& muteKey = std::string(),
             const std::string& label = std::string(), bool call = false);
    std::vector<Item> items() const;                   // newest first
    unsigned unread() const;                           // added since the menu last looked
    void markSeen();
private:
    mutable std::mutex mu_;
    std::vector<Item> v_;                              // oldest first
    unsigned unread_ = 0;
};

// The optional permanent overlay: ONE Aroma "dynamic" notification whose text is updated in place. Does nothing without the module.
namespace overlay {
void set(const std::string& text);    // shows it, or updates the text (re-creates it if the module dropped it)
void clear();                         // removes it
void setSink(std::function<void(const std::string& text, bool clear)> s);   // host tests
}

// Paces notifications: the module stacks them on screen, so a busy chat would bury the game. Keeps the newest few and releases one
// every `spacingMs`. Used from one thread.
class Queue {
public:
    explicit Queue(size_t maxItems = 4, int64_t spacingMs = 2500) : max_(maxItems), spacing_(spacingMs) {}
    void push(std::string text, bool error = false);
    // Calls `out` for at most one queued notification whose time has come.
    void pump(int64_t nowMs, const std::function<void(const std::string&, bool)>& out);
    size_t size() const { return q_.size(); }
    void clear() { q_.clear(); }
private:
    struct Item { std::string text; bool error; };
    std::deque<Item> q_;
    size_t max_;
    int64_t spacing_, nextAt_ = 0;
};

} // namespace notify
} // namespace dv
