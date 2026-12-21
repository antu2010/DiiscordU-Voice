#include "dv_browser.h"

namespace dv {

namespace {
const char* kDmsName = "Direct messages";
}

void Browser::ensureLoaded(bool force) {
    if (load_ == Load::Loaded && !force) return;
    if (load_ == Load::Failed && !force) return;
    library::Overview ov;
    std::string err;
    if (be_.overview && be_.overview(ov, err, force)) {
        ov_ = std::move(ov);
        load_ = Load::Loaded;
        if (place_ > (int)ov_.servers.size()) place_ = 0;
        if (force) { chans_ = Chans::None; chansFor_ = -1; }
    } else {
        load_ = Load::Failed;
        error_ = err.empty() ? "Could not load" : err;
    }
}

std::string Browser::placeName(int i) const {
    if (i == 0) return std::string(kDmsName) + " (" + std::to_string(ov_.dms.size()) + ")";
    return ov_.servers[(size_t)(i - 1)].name;
}

int Browser::channelCount() const {
    if (load_ != Load::Loaded) return 0;
    if (place_ == 0) return (int)ov_.dms.size();
    return chans_ == Chans::Loaded && chansFor_ == place_ ? (int)vc_.size() : 0;
}

void Browser::ensureChannels() {
    if (load_ != Load::Loaded || place_ == 0) return;           // the DMs come with the overview
    if (chans_ == Chans::Loaded && chansFor_ == place_) return;
    if (chans_ == Chans::Failed && chansFor_ == place_) return;
    chansFor_ = place_;
    chan_ = 0;
    std::vector<VoiceChannel> v;
    std::string err;
    if (be_.channels && be_.channels(ov_.servers[(size_t)(place_ - 1)].id, v, err)) { vc_ = std::move(v); chans_ = Chans::Loaded; }
    else { vc_.clear(); chans_ = Chans::Failed; chanError_ = err.empty() ? "Could not load" : err; }
}

void Browser::placeChanged() {
    chan_ = 0;
    note_.clear();
    chans_ = Chans::None;
    chansFor_ = -1;
    vc_.clear();
}

void Browser::browse(const Pad& p, int& idx, int n, int big) {
    const int dir = p.isHeld(btn::LEFT) ? -1 : (p.isHeld(btn::RIGHT) ? 1 : 0);
    if (dir != heldDir_) { heldDir_ = dir; heldFrames_ = 0; }
    if (dir) {
        heldFrames_++;
        if (text::repeatStep(heldFrames_)) idx = text::stepIndex(idx, dir, n);
    }
    if (p.pressed(btn::L)) idx = text::stepIndex(idx, -big, n);
    if (p.pressed(btn::R)) idx = text::stepIndex(idx, big, n);
}

// ---- Library

std::string Browser::libraryText() {
    if (load_ == Load::NotLoaded) return "Loading...";
    if (load_ == Load::Failed) return error_ + " (A: try again)";
    if (!note_.empty()) return note_;
    std::string s = std::to_string(ov_.servers.size()) + " servers, " + std::to_string(ov_.dms.size()) + " DMs";
    if (!ov_.warning.empty()) s = ov_.warning;
    return s;
}

void Browser::libraryInput(const Pad& p) {
    ensureLoaded();
    if (p.pressed(btn::A) && load_ == Load::Failed) ensureLoaded(true);
    else if (p.pressed(btn::Y) && load_ == Load::Loaded) { ensureLoaded(true); note_ = load_ == Load::Loaded ? "Refreshed" : ""; }
}

// ---- Place

std::string Browser::placeText(bool hl, int64_t now) {
    if (load_ == Load::NotLoaded) return "Loading...";
    if (load_ == Load::Failed) return "-";
    return text::scrollLine(place_, placeCount(), placeName(place_), hl, now);
}

void Browser::placeInput(const Pad& p) {
    ensureLoaded();
    if (load_ != Load::Loaded) return;
    const int before = place_;
    browse(p, place_, placeCount(), 10);
    if (place_ != before) placeChanged();
    if (p.pressed(btn::A)) { note_.clear(); ensureChannels(); }       // open it now rather than when the cursor gets to Channel
}

// ---- Channel

std::string Browser::channelText(bool hl, int64_t now) {
    if (load_ == Load::NotLoaded) return "Loading...";
    if (load_ != Load::Loaded) return "-";
    if (place_ == 0) {
        if (ov_.dms.empty()) return "No conversations";
        const Dm& d = ov_.dms[(size_t)chan_];
        return text::scrollLine(chan_, (int)ov_.dms.size(), (d.group ? "(group) " : "") + d.name, hl, now);
    }
    if (chansFor_ != place_ || chans_ == Chans::None) return hl ? "Loading..." : "Press A on Place";
    if (chans_ == Chans::Failed) return chanError_;
    const VoiceChannel& c = vc_[(size_t)chan_];
    return text::scrollLine(chan_, (int)vc_.size(), (c.stage() ? "(stage) " : "") + c.name, hl, now);
}

void Browser::channelInput(const Pad& p) {
    ensureLoaded();
    if (load_ != Load::Loaded) return;
    ensureChannels();
    const int n = channelCount();
    if (n <= 0) return;
    browse(p, chan_, n, 5);
    if (chan_ >= n) chan_ = 0;
    if (p.pressed(btn::A)) {
        Target t;
        if (place_ == 0) {
            const Dm& d = ov_.dms[(size_t)chan_];
            t.channelId = d.id;
            t.label = d.name;
            t.people = d.people;
        } else {
            const VoiceChannel& c = vc_[(size_t)chan_];
            t.guildId = ov_.servers[(size_t)(place_ - 1)].id;
            t.channelId = c.id;
            t.label = ov_.servers[(size_t)(place_ - 1)].name + " > " + c.name;
        }
        const std::string why = be_.join ? be_.join(t) : "Not available";
        note_ = why.empty() ? "Joining: " + text::clip(text::displayText(t.label), 40) : why;
    } else if (p.pressed(btn::X)) {
        if (be_.toggleMute) be_.toggleMute();
    } else if (p.pressed(btn::Y)) {
        if (be_.leave) be_.leave();
        note_ = "Left the call";
    }
}

} // namespace dv
