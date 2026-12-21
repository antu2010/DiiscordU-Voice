// dv_text.h -- text helpers for the plugin's menu lines. Pure (no wut, no network): host-tested by tests/host/test_text.cpp.
//
// The Aroma plugin menu draws every item as ONE line and hands the plugin an 80-byte buffer (79 characters plus the end
// marker) for the value on the right. Server, channel and person names come from Discord and can be anything: emoji,
// Japanese, 100 characters long. So every name goes through displayText() (characters the console's font cannot draw
// become "?"), then through clip() or marquee() (cut, or scroll) before it is handed to the menu.
//
// Same technique as Ufin-BGM's picker (one highlighted line you step through with Left/Right instead of one menu item
// per entry): re-implemented here so this repository does not depend on that one.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace dv {
namespace text {

constexpr size_t kValueBytes = 60;   // one menu line (the system's buffer is 80 bytes including the end marker)

// Control characters (a stray newline would break the one-line layout) become spaces; runs of spaces collapse.
inline std::string cleanText(const std::string& in) {
    std::string out;
    for (char c : in) {
        const char o = ((unsigned char)c < 0x20 || c == 0x7f) ? ' ' : c;
        if (o == ' ' && (out.empty() || out.back() == ' ')) continue;
        out += o;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Can the menu's font (the Wii U's standard one) draw this code point? Latin with accents, Greek, Cyrillic and common
// punctuation yes; Japanese / Chinese / Korean and emoji no (they would be wide empty boxes).
inline bool glyphOk(uint32_t cp) {
    return (cp >= 0x20 && cp < 0x7F) || (cp >= 0xA0 && cp <= 0x17F) || (cp >= 0x370 && cp <= 0x52F) ||
           (cp >= 0x2010 && cp <= 0x2027) || cp == 0x20AC || cp == 0x2122;
}

// cleanText() plus: every run of characters the font cannot draw becomes one "?".
inline std::string displayText(const std::string& in) {
    const std::string s = cleanText(in);
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = (unsigned char)s[i];
        uint32_t cp = c;
        size_t len = 1;
        bool valid = true;
        if (c >= 0xF0 && c < 0xF8) { len = 4; cp = c & 0x07; }
        else if (c >= 0xE0 && c < 0xF0) { len = 3; cp = c & 0x0F; }
        else if (c >= 0xC2 && c < 0xE0) { len = 2; cp = c & 0x1F; }
        else if (c >= 0x80) valid = false;
        if (valid && len > 1) {
            if (i + len > s.size()) valid = false;
            else for (size_t k = 1; k < len; k++) {
                const unsigned char cc = (unsigned char)s[i + k];
                if ((cc & 0xC0) != 0x80) { valid = false; break; }
                cp = (cp << 6) | (cc & 0x3F);
            }
        }
        if (!valid) { len = 1; cp = 0xFFFFFFFFu; }
        if (valid && glyphOk(cp)) out.append(s, i, len);
        else out += '?';
        i += len;
    }
    for (size_t pos = out.find("??"); pos != std::string::npos; pos = out.find("??")) out.erase(pos, 1);
    for (size_t pos = out.find("? ?"); pos != std::string::npos; pos = out.find("? ?")) out.erase(pos + 1, 2);
    return out;
}

// At most `maxBytes` bytes, cut on a UTF-8 character boundary, "..." appended when something was cut.
inline std::string clip(const std::string& in, size_t maxBytes) {
    if (in.size() <= maxBytes) return in;
    if (maxBytes <= 3) return in.substr(0, maxBytes);
    size_t cut = maxBytes - 3;
    while (cut > 0 && (((unsigned char)in[cut]) & 0xC0) == 0x80) cut--;
    return in.substr(0, cut) + "...";
}

inline std::vector<std::string> splitChars(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (i + len > s.size()) len = s.size() - i;
        out.push_back(s.substr(i, len));
        i += len;
    }
    return out;
}

// A text that is too long for its line scrolls: a window of `cols` characters (at most `maxBytes` bytes) that rests at
// the start for 1.5 s and then moves along the text. The window depends only on `nowMs`. A text that fits is returned as is.
inline std::string marquee(const std::string& text, size_t cols, int64_t nowMs, size_t maxBytes = kValueBytes) {
    std::vector<std::string> cps = splitChars(text);
    if (cps.size() <= cols && text.size() <= maxBytes) return text;
    if (cols == 0) return std::string();
    for (int i = 0; i < 3; i++) cps.push_back(" ");
    const int64_t len = (int64_t)cps.size();
    const int64_t pause = 6;
    const int64_t step = (nowMs < 0 ? 0 : nowMs) / 250;
    const int64_t s = step % (len + pause);
    const int64_t offset = s < pause ? 0 : s - pause;
    std::string out;
    size_t n = 0;
    for (int64_t i = 0; i < len && n < cols; i++) {
        const std::string& cp = cps[(size_t)((offset + i) % len)];
        if (out.size() + cp.size() > maxBytes) break;
        out += cp;
        n++;
    }
    return out;
}

// "< 3/12  Gaming server >" while highlighted (so the user sees Left/Right work), the same without the arrows
// otherwise. A long name scrolls. The counter comes first so it never scrolls away.
inline std::string scrollLine(int index, int total, const std::string& text, bool highlighted, int64_t nowMs, size_t maxBytes = kValueBytes) {
    char head[32];
    std::snprintf(head, sizeof(head), "%s%d/%d  ", highlighted ? "< " : "", index + 1, total);
    const std::string tail = highlighted ? " >" : "";
    const size_t fixed = std::string(head).size() + tail.size();
    const size_t room = maxBytes > fixed ? maxBytes - fixed : 0;
    const size_t kLineCols = 40;
    const size_t cols = std::min(room, kLineCols > fixed ? kLineCols - fixed : (size_t)8);
    return std::string(head) + marquee(displayText(text), cols, nowMs, room) + tail;
}

// The display name, unless the Wii U font cannot draw most of it (fancy Unicode names would show as "?????"): then the username.
inline std::string pickName(const std::string& global, const std::string& user) {
    if (global.empty()) return user;
    if (user.empty()) return global;
    const std::string d = displayText(global);
    size_t lost = 0, kept = 0;
    for (char c : d) { if (c == '?') lost++; else if (c != ' ') kept++; }
    for (char c : global) if (c == '?' && lost) lost--;          // question marks that were really there
    return lost > 0 && lost * 2 >= kept ? user : global;
}

// Moves `delta` places through a list of `n`, wrapping at both ends. An empty list stays at 0.
inline int stepIndex(int current, int delta, int n) {
    if (n <= 0) return 0;
    int v = (current + delta) % n;
    if (v < 0) v += n;
    return v;
}

// Hold-to-repeat for Left/Right: the first press moves one step; after `delayFrames` held, one step every `everyFrames`.
inline bool repeatStep(int heldFrames, int delayFrames = 24, int everyFrames = 4) {
    if (heldFrames <= 1) return heldFrames == 1;
    return heldFrames > delayFrames && ((heldFrames - delayFrames) % everyFrames) == 0;
}

inline std::string foldCase(const std::string& s) {
    std::string o = s;
    for (char& c : o) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return o;
}

// "2:05" / "1:02:05" for the call timer.
inline std::string clock(uint32_t seconds) {
    char b[24];
    if (seconds >= 3600) std::snprintf(b, sizeof(b), "%u:%02u:%02u", seconds / 3600, (seconds / 60) % 60, seconds % 60);
    else std::snprintf(b, sizeof(b), "%u:%02u", seconds / 60, seconds % 60);
    return b;
}

} // namespace text
} // namespace dv
