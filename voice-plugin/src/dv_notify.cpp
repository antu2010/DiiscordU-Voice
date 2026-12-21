#include "dv_notify.h"

#include <algorithm>
#include <cmath>

#include "dv_log.h"
#include "dv_text.h"

#ifdef __WIIU__
#include <notifications/notifications.h>
#endif

namespace dv {
namespace notify {

namespace {
bool g_ok = false;
Sink g_sink;
constexpr size_t kMaxLine = 72;    // bytes: one notification line
}

void init() {
#ifdef __WIIU__
    if (g_ok) return;                       // called again at every application start until it works
    const NotificationModuleStatus r = NotificationModule_InitLibrary();
    g_ok = r == NOTIFICATION_MODULE_RESULT_SUCCESS;
    DV_LOG("notifications: init %s (status %d)", g_ok ? "ok" : "FAILED: no notifications", (int)r);
#endif
}

void shutdown() {
#ifdef __WIIU__
    overlay::clear();
    if (g_ok) NotificationModule_DeInitLibrary();
    g_ok = false;
#endif
}

bool available() { return g_sink ? true : g_ok; }

void setSink(Sink s) { g_sink = std::move(s); }

void show(const std::string& textIn, bool error) {
    const std::string t = text::clip(text::displayText(textIn), kMaxLine);
    if (t.empty()) return;
    if (g_sink) { g_sink(t, error); return; }
#ifdef __WIIU__
    DV_LOG("notification shown (%u bytes)%s", (unsigned)t.size(), g_ok ? "" : " (not shown: module not initialised)");   // never the text: it holds messages
    if (!g_ok) return;
    if (error) NotificationModule_AddErrorNotification(t.c_str());
    else NotificationModule_AddInfoNotification(t.c_str());
#endif
}

std::string messageText(const std::string& nameIn, const std::string& contentIn, bool preview, bool mention) {
    std::string name = text::clip(text::displayText(nameIn), 24);
    if (name.empty()) name = "Someone";
    if (!preview) return mention ? name + " mentioned you" : name + " sent a message";
    const std::string content = text::displayText(contentIn);
    if (content.empty()) return name + " sent an attachment";
    return name + (mention ? " (mention): " : ": ") + content;
}

namespace {
bool isDigits(const std::string& s, size_t a, size_t b) {
    if (a >= b) return false;
    for (size_t i = a; i < b; i++) if (s[i] < '0' || s[i] > '9') return false;
    return true;
}
}

std::string cleanContent(const std::string& in, const std::vector<std::pair<std::string, std::string>>& mentions) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i] != '<') { out += in[i]; continue; }
        const size_t end = in.find('>', i);
        if (end == std::string::npos || end - i > 80) { out += in[i]; continue; }
        const size_t a = i + 1;                                    // the text between < and >
        std::string rep;
        bool done = false;
        if (a < end && in[a] == '@') {
            size_t b = a + 1;
            const bool role = b < end && in[b] == '&';
            if (b < end && (in[b] == '!' || in[b] == '&')) b++;
            if (isDigits(in, b, end)) {
                done = true;
                if (role) rep = "@role";
                else {
                    rep = "@user";
                    const std::string id = in.substr(b, end - b);
                    for (const auto& m : mentions) if (m.first == id && !m.second.empty()) { rep = "@" + m.second; break; }
                }
            }
        } else if (a < end && in[a] == '#' && isDigits(in, a + 1, end)) {
            done = true; rep = "#channel";
        } else if (a < end && (in[a] == ':' || (in[a] == 'a' && a + 1 < end && in[a + 1] == ':'))) {
            const size_t n0 = in.find(':', a) + 1;                 // <:name:id>  or  <a:name:id>
            const size_t n1 = n0 < end ? in.find(':', n0) : std::string::npos;
            if (n1 != std::string::npos && n1 < end && n1 > n0 && isDigits(in, n1 + 1, end)) { done = true; rep = ":" + in.substr(n0, n1 - n0) + ":"; }
        } else if (end - a > 2 && in[a] == 't' && in[a + 1] == ':' && in[a + 2] >= '0' && in[a + 2] <= '9') {
            done = true; rep = "(time)";
        }
        if (!done) { out += in[i]; continue; }
        out += rep;
        i = end;
    }
    return out;
}

std::string ageText(int64_t ms) {
    if (ms < 5000) return "now";
    const int64_t sec = ms / 1000;
    if (sec < 60) return std::to_string(sec) + "s";
    if (sec < 3600) return std::to_string(sec / 60) + "m";
    return std::to_string(std::min<int64_t>(sec / 3600, 99)) + "h";
}

std::vector<int16_t> makeChime(int rate, int volumePercent) {
    if (rate < 8000) rate = 8000;
    if (volumePercent < 0) volumePercent = 0;
    if (volumePercent > 100) volumePercent = 100;
    const double notes[2] = {880.0, 1318.5};                       // A5 then E6
    const int perNote = rate * 110 / 1000, tail = rate * 60 / 1000;
    const int total = perNote * 2 + tail;
    std::vector<int16_t> pcm((size_t)total, 0);
    const double amp = 14000.0 * volumePercent / 100.0, pi2 = 6.283185307179586;
    for (int n = 0; n < 2; n++) {
        const int len = n == 0 ? perNote : perNote + tail;
        for (int i = 0; i < len; i++) {
            const double att = i < rate / 500 ? (double)i / (rate / 500) : 1.0;                // 2 ms attack: no click
            const double dec = std::exp(-3.5 * i / (double)len);                                  // smooth fade
            pcm[(size_t)(n * perNote + i)] = (int16_t)(amp * att * dec * std::sin(pi2 * notes[n] * i / rate));
        }
    }
    return pcm;
}

std::vector<std::string> parseReplies(const std::string& in) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i <= in.size() && out.size() < 8) {
        size_t e = in.find('\n', i);
        if (e == std::string::npos) e = in.size();
        std::string l = in.substr(i, e - i);
        i = e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        size_t a = 0;
        while (a < l.size() && (l[a] == ' ' || l[a] == '\t')) a++;
        l = l.substr(a);
        if (l.empty() || l[0] == '#') continue;
        if (l.size() > 120) l.resize(120);
        out.push_back(l);
    }
    return out;
}

void Recent::add(const std::string& text, int64_t nowMs, const std::string& channelId, const std::string& muteKey,
                 const std::string& label, bool call) {
    std::lock_guard<std::mutex> l(mu_);
    if (v_.size() >= kMax) v_.erase(v_.begin());
    v_.push_back({text, nowMs, channelId, muteKey, label, call});
    unread_++;
}

std::vector<Recent::Item> Recent::items() const {
    std::lock_guard<std::mutex> l(mu_);
    return std::vector<Item>(v_.rbegin(), v_.rend());
}

unsigned Recent::unread() const { std::lock_guard<std::mutex> l(mu_); return unread_; }
void Recent::markSeen() { std::lock_guard<std::mutex> l(mu_); unread_ = 0; }

namespace overlay {
namespace {
std::function<void(const std::string&, bool)> g_osink;
#ifdef __WIIU__
bool g_have = false;
NotificationModuleHandle g_handle = {};
#endif
}

void setSink(std::function<void(const std::string&, bool)> s) { g_osink = std::move(s); }

void set(const std::string& textIn) {
    const std::string t = text::clip(text::displayText(textIn), kMaxLine);
    if (t.empty()) { clear(); return; }
    if (g_osink) { g_osink(t, false); return; }
#ifdef __WIIU__
    if (!g_ok) return;
    if (g_have) {
        if (NotificationModule_UpdateDynamicNotificationText(g_handle, t.c_str()) == NOTIFICATION_MODULE_RESULT_SUCCESS) return;
        g_have = false;                                              // the module dropped it (new application ...): create a new one
    }
    g_have = NotificationModule_AddDynamicNotification(t.c_str(), &g_handle) == NOTIFICATION_MODULE_RESULT_SUCCESS;
#endif
}

void clear() {
    if (g_osink) { g_osink("", true); return; }
#ifdef __WIIU__
    if (g_have) NotificationModule_FinishDynamicNotification(g_handle, 0.5f);
    g_have = false;
#endif
}
} // namespace overlay

void Queue::push(std::string text, bool error) {
    if (text.empty()) return;
    if (q_.size() >= max_) q_.pop_front();          // keep the newest
    q_.push_back({std::move(text), error});
}

void Queue::pump(int64_t nowMs, const std::function<void(const std::string&, bool)>& out) {
    if (q_.empty() || nowMs < nextAt_) return;
    Item it = std::move(q_.front());
    q_.pop_front();
    nextAt_ = nowMs + spacing_;
    out(it.text, it.error);
}

} // namespace notify
} // namespace dv
