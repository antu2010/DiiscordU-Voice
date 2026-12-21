#include "dv_config.h"

#include <cstdio>

#include <nlohmann/json.hpp>

#include "util/json_safe.h"

namespace dv {

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void sanitize(Settings& s) {
    s.micGain = clampi(s.micGain, 0, 400);
    s.micGateDb = clampi(s.micGateDb, -80, -20);
    s.micMaxDelayMs = clampi(s.micMaxDelayMs, 60, 300);
    s.outVolume = clampi(s.outVolume, 0, 300);
    if (s.route < 1 || s.route > 3) s.route = 3;
    s.status = clampi(s.status, 0, 2);
    s.idleGatewaySec = clampi(s.idleGatewaySec, 5, 300);
    s.notifyMessages = clampi(s.notifyMessages, 0, 2);
    s.soundVolume = clampi(s.soundVolume, 0, 100);
    if (s.account.size() > 128) s.account.resize(128);
}

std::string serialize(const Settings& s) {
    djson::Json o = djson::Json::object();
    o["account"] = s.account; o["mute_on_join"] = s.muteOnJoin; o["echo_cancel"] = s.echoCancel;
    o["mic_gain"] = s.micGain; o["mic_gate_db"] = s.micGateDb; o["mic_max_delay_ms"] = s.micMaxDelayMs; o["out_volume"] = s.outVolume; o["route"] = s.route; o["console_icon"] = s.consoleIcon;
    o["status"] = s.status; o["ring_dm"] = s.ringDm; o["bad_network"] = s.badNetwork; o["idle_gateway_sec"] = s.idleGatewaySec;
    o["notify_messages"] = s.notifyMessages; o["notify_preview"] = s.notifyPreview; o["notify_call"] = s.notifyCall;
    o["write_log"] = s.writeLog; o["notify_everyone"] = s.notifyEveryone; o["quiet_in_call"] = s.quietInCall; o["notify_toast"] = s.notifyToast; o["notify_sound"] = s.notifySound; o["sound_volume"] = s.soundVolume; o["overlay"] = s.overlay;
    return djson::dump(o);
}

bool parse(const std::string& text, Settings& out) {
    djson::Json doc;
    if (!djson::parse(text, doc, djson::kMaxSmallPayload) || !doc.is_object()) return false;
    const djson::View v(doc);
    Settings s;
    if (v["account"].isString()) s.account = v.str("account", djson::kMaxName);
    if (v["mute_on_join"].isBool()) s.muteOnJoin = v.flag("mute_on_join");
    if (v["echo_cancel"].isBool()) s.echoCancel = v.flag("echo_cancel");
    if (v["mic_gain"].isNumber()) s.micGain = v.integer("mic_gain", s.micGain);
    if (v["mic_gate_db"].isNumber()) s.micGateDb = v.integer("mic_gate_db", s.micGateDb);
    if (v["mic_max_delay_ms"].isNumber()) s.micMaxDelayMs = v.integer("mic_max_delay_ms", s.micMaxDelayMs);
    if (v["out_volume"].isNumber()) s.outVolume = v.integer("out_volume", s.outVolume);
    if (v["route"].isNumber()) s.route = v.integer("route", s.route);
    if (v["console_icon"].isBool()) s.consoleIcon = v.flag("console_icon");
    if (v["status"].isNumber()) s.status = v.integer("status", s.status);
    if (v["ring_dm"].isBool()) s.ringDm = v.flag("ring_dm");
    if (v["bad_network"].isBool()) s.badNetwork = v.flag("bad_network");
    if (v["idle_gateway_sec"].isNumber()) s.idleGatewaySec = v.integer("idle_gateway_sec", s.idleGatewaySec);
    if (v["notify_messages"].isNumber()) s.notifyMessages = v.integer("notify_messages", s.notifyMessages);
    if (v["notify_preview"].isBool()) s.notifyPreview = v.flag("notify_preview");
    if (v["notify_call"].isBool()) s.notifyCall = v.flag("notify_call");
    if (v["write_log"].isBool()) s.writeLog = v.flag("write_log");
    if (v["notify_everyone"].isBool()) s.notifyEveryone = v.flag("notify_everyone");
    if (v["quiet_in_call"].isBool()) s.quietInCall = v.flag("quiet_in_call");
    if (v["notify_toast"].isBool()) s.notifyToast = v.flag("notify_toast");
    if (v["notify_sound"].isBool()) s.notifySound = v.flag("notify_sound");
    if (v["sound_volume"].isNumber()) s.soundVolume = v.integer("sound_volume", s.soundVolume);
    if (v["overlay"].isBool()) s.overlay = v.flag("overlay");
    sanitize(s);
    out = s;
    return true;
}

bool loadSettings(const char* path, Settings& out) {
    out = Settings();
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    std::string text;
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && text.size() < 64 * 1024) text.append(buf, n);
    fclose(f);
    return parse(text, out);
}

bool saveSettings(const char* path, const Settings& s) {
    const std::string tmp = std::string(path) + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    const std::string text = serialize(s);
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = (fclose(f) == 0) && ok;
    if (!ok) { remove(tmp.c_str()); return false; }
    if (rename(tmp.c_str(), path) != 0) { remove(path); if (rename(tmp.c_str(), path) != 0) { remove(tmp.c_str()); return false; } }
    return true;
}

} // namespace dv
