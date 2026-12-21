#include "dv_skim.h"
#include "dv_text.h"

#include <cstdlib>
#include <new>
#include <cstring>

#include <zlib.h>

namespace dv {
namespace skim {

// ================================================================================================ JsonScanner

void JsonScanner::reset() {
    m_ = Message();
    depth_ = 0;
    std::memset(kind_, 0, sizeof(kind_));
    std::memset(expectKey_, 0, sizeof(expectKey_));
    for (std::string& k : key_) k.clear();
    mentionId_.clear(); mentionUser_.clear(); mentionGlobal_.clear();
    inStr_ = esc_ = strKey_ = strCollect_ = false;
    uSkip_ = 0;
    str_.clear();
    inPrim_ = false;
    prim_.clear();
    rec_ = dStarted_ = false;
    bad_ = done_ = false;
    total_ = 0;
}

// A value string is worth keeping only at these places: t, d.session_id, d.resume_gateway_url, d.user.id, and for notifications
// d.channel_id, d.guild_id, d.content, d.author.{id,username,global_name}, d.mentions[].id, d.ringing[].
// (Collected whatever the event: the scanner may see "t" after "d". What is used is decided when the message is complete.)
bool JsonScanner::wantString() const {
    if (depth_ == 1 && kind_[1] == 'o') return key_[1] == "t";
    if (kind_[1] != 'o' || key_[1] != "d") return false;
    if (depth_ == 2 && kind_[2] == 'o')
        return key_[2] == "session_id" || key_[2] == "resume_gateway_url" || key_[2] == "channel_id" || key_[2] == "guild_id" || key_[2] == "content";
    if (depth_ == 3 && kind_[2] == 'o' && kind_[3] == 'o') {
        if (key_[2] == "user") return key_[3] == "id";
        if (key_[2] == "author") return key_[3] == "id" || key_[3] == "username" || key_[3] == "global_name";
    }
    if (depth_ == 3 && kind_[2] == 'o' && kind_[3] == 'a') return key_[2] == "ringing";                    // an array of id strings
    if (depth_ == 4 && kind_[2] == 'o' && kind_[3] == 'a' && kind_[4] == 'o') return key_[2] == "mentions" && (key_[4] == "id" || key_[4] == "username" || key_[4] == "global_name");   // [{"id":..,"username":..},..]
    return false;
}

void JsonScanner::beginString() {
    inStr_ = true;
    esc_ = false;
    uSkip_ = 0;
    str_.clear();
    strKey_ = depth_ >= 1 && kind_[depth_] == 'o' && expectKey_[depth_];
    strCollect_ = strKey_ || wantString();
}

void JsonScanner::deliverString() {
    if (depth_ == 1) { if (key_[1] == "t") m_.type = str_; }
    else if (depth_ == 2) {
        if (key_[2] == "session_id") m_.sessionId = str_;
        else if (key_[2] == "resume_gateway_url") m_.resumeUrl = str_;
        else if (key_[2] == "channel_id") m_.channelId = str_;
        else if (key_[2] == "guild_id") m_.guildId = str_;
        else if (key_[2] == "content") m_.content = str_.size() > 400 ? str_.substr(0, 400) : str_;
    } else if (depth_ == 3) {
        if (kind_[3] == 'a') { if (m_.ringing.size() < Message::kMaxIds) m_.ringing.push_back(str_); }     // d.ringing[]
        else if (key_[2] == "author") {
            if (key_[3] == "id") m_.authorId = str_;
            else if (key_[3] == "username") m_.authorName = str_;
            else if (key_[3] == "global_name") m_.authorGlobal = str_;
        } else if (key_[3] == "id") m_.userId = str_;
    } else if (depth_ == 4) {
        if (key_[4] == "id") mentionId_ = str_;                                                            // d.mentions[]: committed when the element closes
        else if (key_[4] == "username") mentionUser_ = str_.size() > 40 ? str_.substr(0, 40) : str_;
        else if (key_[4] == "global_name") mentionGlobal_ = str_.size() > 40 ? str_.substr(0, 40) : str_;
    }
}

void JsonScanner::endString() {
    inStr_ = false;
    if (strKey_) {
        if (depth_ >= 1 && depth_ <= 4) key_[depth_] = str_.size() > 24 ? str_.substr(0, 24) : str_;
        expectKey_[depth_] = false;
    } else if (strCollect_) {
        deliverString();
    }
    strKey_ = strCollect_ = false;
}

void JsonScanner::deliverPrimitive() {
    if (depth_ == 2 && kind_[1] == 'o' && kind_[2] == 'o' && key_[1] == "d") {     // d.type, d.mention_everyone
        if (key_[2] == "type") m_.msgType = (int)std::strtol(prim_.c_str(), nullptr, 10);
        else if (key_[2] == "mention_everyone") m_.mentionEveryone = prim_ == "true";
        return;
    }
    if (depth_ != 1 || kind_[1] != 'o') return;
    if (key_[1] == "op") m_.op = (int)std::strtol(prim_.c_str(), nullptr, 10);
    else if (key_[1] == "s") { if (prim_ != "null") { m_.hasSeq = true; m_.seq = std::strtoll(prim_.c_str(), nullptr, 10); } }
    else if (key_[1] == "t") { /* "t": null */ }
}

void JsonScanner::endPrimitive() {
    inPrim_ = false;
    deliverPrimitive();
    prim_.clear();
}

void JsonScanner::container(char open) {
    if (depth_ + 1 > kMaxDepth) { bad_ = true; return; }
    depth_++;
    kind_[depth_] = open == '{' ? 'o' : 'a';
    expectKey_[depth_] = open == '{';
    if (depth_ >= 1 && depth_ <= 4) key_[depth_].clear();
    if (inMention()) { mentionId_.clear(); mentionUser_.clear(); mentionGlobal_.clear(); }
}

void JsonScanner::closeContainer() {
    if (depth_ <= 0) { bad_ = true; return; }
    if (inMention() && !mentionId_.empty() && m_.mentionIds.size() < Message::kMaxIds) {
        m_.mentionIds.push_back(mentionId_);
        m_.mentionNames.push_back(text::pickName(mentionGlobal_, mentionUser_));
    }
    depth_--;
    if (depth_ == 0) done_ = true;
}

void JsonScanner::feed(const char* p, size_t n) {
    total_ += n;
    m_.bytes = total_;
    for (size_t i = 0; i < n; i++) {
        const char c = p[i];

        if (inStr_) {
            // Fast path: a string nobody wants (most of a READY) is skipped without copying.
            if (!strCollect_ && !rec_ && !esc_ && uSkip_ == 0) {
                while (i < n && p[i] != '"' && p[i] != '\\') i++;
                if (i >= n) break;
                if (p[i] == '"') endString();
                else esc_ = true;
                continue;
            }
            if (rec_ && !(m_.dTooBig)) {
                if (m_.d.size() < dCap_) m_.d += c; else { m_.dTooBig = true; m_.d.clear(); }
            }
            if (uSkip_ > 0) { uSkip_--; continue; }
            if (esc_) {
                esc_ = false;
                if (strCollect_) {
                    switch (c) {
                        case 'n': str_ += '\n'; break;
                        case 't': str_ += '\t'; break;
                        case 'r': str_ += '\r'; break;
                        case 'b': case 'f': break;
                        case 'u': str_ += '?'; uSkip_ = 4; break;
                        default: str_ += c; break;       // \" \\ \/
                    }
                } else if (c == 'u') uSkip_ = 4;
                continue;
            }
            if (c == '\\') { esc_ = true; continue; }
            if (c == '"') { endString(); continue; }
            if (strCollect_ && str_.size() < 1024) str_ += c;
            continue;
        }

        if (inPrim_) {
            const bool delim = c == ',' || c == '}' || c == ']' || c == ' ' || c == '\n' || c == '\r' || c == '\t';
            if (!delim) {
                if (rec_ && !m_.dTooBig) { if (m_.d.size() < dCap_) m_.d += c; else { m_.dTooBig = true; m_.d.clear(); } }
                if (prim_.size() < 32) prim_ += c;
                continue;
            }
            endPrimitive();                    // the delimiter itself is handled below
        }

        // --- recording the raw "d" member: everything from after the colon up to the top-level , or }
        if (rec_) {
            if (depth_ == 1 && (c == ',' || c == '}')) rec_ = false;
            else if (dStarted_ || !(c == ' ' || c == '\n' || c == '\r' || c == '\t')) {
                dStarted_ = true;
                if (!m_.dTooBig) { if (m_.d.size() < dCap_) m_.d += c; else { m_.dTooBig = true; m_.d.clear(); } }
            }
        }

        switch (c) {
            case ' ': case '\n': case '\r': case '\t': break;
            case '{': case '[': container(c); break;
            case '}': case ']': closeContainer(); break;
            case ',': if (depth_ >= 1 && kind_[depth_] == 'o') expectKey_[depth_] = true; break;
            case ':':
                if (depth_ == 1 && key_[1] == "d" && !rec_) { rec_ = true; dStarted_ = false; m_.d.clear(); m_.dTooBig = false; }
                break;
            case '"': beginString(); break;
            default: inPrim_ = true; prim_.assign(1, c); break;
        }
        if (bad_) return;
    }
}

bool JsonScanner::finish(Message& out) {
    if (inPrim_) endPrimitive();
    while (!m_.d.empty() && (m_.d.back() == ' ' || m_.d.back() == '\n' || m_.d.back() == '\r' || m_.d.back() == '\t')) m_.d.pop_back();
    m_.ok = done_ && !bad_ && depth_ == 0 && !inStr_;
    out = std::move(m_);
    out.bytes = total_;
    reset();
    return out.ok;
}

// ================================================================================================ ZlibSkim

ZlibSkim::ZlibSkim() { init(); }

ZlibSkim::~ZlibSkim() {
    if (zs_) { if (ok_) inflateEnd(zs_); delete zs_; }
}

bool ZlibSkim::init() {
    if (zs_) { if (ok_) inflateEnd(zs_); delete zs_; zs_ = nullptr; }
    zs_ = new (std::nothrow) z_stream();
    if (!zs_) { ok_ = false; return false; }
    std::memset(zs_, 0, sizeof(*zs_));
    ok_ = inflateInit(zs_) == Z_OK;
    return ok_;
}

void ZlibSkim::reset() {
    init();
    tail_[0] = tail_[1] = tail_[2] = tail_[3] = 1;
    scanner_.reset();
}

ZlibSkim::Status ZlibSkim::feed(const uint8_t* data, size_t len, Message& out) {
    if (!ok_ && !init()) return Status::Error;
    zs_->next_in = const_cast<Bytef*>(data);
    zs_->avail_in = (uInt)len;
    bool failed = false;
    do {
        zs_->next_out = out_;
        zs_->avail_out = sizeof(out_);
        const int r = inflate(zs_, Z_SYNC_FLUSH);
        const size_t produced = sizeof(out_) - zs_->avail_out;
        if (produced) scanner_.feed(reinterpret_cast<const char*>(out_), produced);
        if (r == Z_STREAM_END) { init(); break; }                  // not expected from Discord; start clean
        if (r != Z_OK && r != Z_BUF_ERROR) { failed = true; break; }
        if (r == Z_BUF_ERROR && produced == 0) break;
    } while (zs_->avail_in > 0 || zs_->avail_out == 0);

    // A message is complete when the stream so far ends with the sync-flush marker 00 00 FF FF.
    for (size_t i = len > 4 ? len - 4 : 0; i < len; i++) { tail_[0] = tail_[1]; tail_[1] = tail_[2]; tail_[2] = tail_[3]; tail_[3] = data[i]; }
    if (failed) { init(); scanner_.reset(); tail_[0] = tail_[1] = tail_[2] = tail_[3] = 1; return Status::Error; }
    if (tail_[0] == 0x00 && tail_[1] == 0x00 && tail_[2] == 0xFF && tail_[3] == 0xFF) {
        scanner_.finish(out);
        if (out.bytes > maxMessage_) maxMessage_ = out.bytes;
        tail_[0] = tail_[1] = tail_[2] = tail_[3] = 1;
        return Status::Complete;
    }
    return Status::Partial;
}

// ================================================================================================ output

namespace {
void esc(std::string& o, const std::string& s) {
    o += '"';
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    o += '"';
}
} // namespace

bool passesThrough(const std::string& n) {
    return n == "VOICE_STATE_UPDATE" || n == "VOICE_SERVER_UPDATE" || n == "RESUMED";
}

std::string synthesize(const Message& m) {
    std::string o = "{\"op\":" + std::to_string(m.op);
    if (m.hasSeq) o += ",\"s\":" + std::to_string(m.seq);
    if (m.op == 0) {
        o += ",\"t\":";
        esc(o, m.type);
        o += ",\"d\":";
        if (m.type == "READY") {
            o += "{\"session_id\":"; esc(o, m.sessionId);
            o += ",\"resume_gateway_url\":"; esc(o, m.resumeUrl);
            o += ",\"user\":{\"id\":"; esc(o, m.userId);
            o += "}}";
        } else if (passesThrough(m.type) && !m.dTooBig && !m.d.empty()) {
            o += m.d;
        } else {
            o += "null";
        }
    } else {
        o += ",\"d\":";
        o += (!m.dTooBig && !m.d.empty()) ? m.d : std::string("null");   // HELLO, INVALID_SESSION ... are tiny
    }
    o += "}";
    return o;
}

// ================================================================================================ transport

net::RecvResult SkimTransport::recv(std::vector<uint8_t>& out, bool& isText) {
    for (int guard = 0; guard < 16; guard++) {          // a bounded amount of work per call, like the Gateway's own loop
        std::vector<uint8_t> raw;
        bool rawText = false;
        const net::RecvResult r = inner_.recv(raw, rawText);
        if (r != net::RecvResult::Message) return r;
        if (rawText) {                                   // plain JSON (not zlib-stream): pass small frames, drop big ones
            stats_.messages++;
            if (raw.size() > 64 * 1024) { stats_.dropped++; continue; }
            out.swap(raw); isText = true; stats_.passed++; return net::RecvResult::Message;
        }
        Message m;
        const ZlibSkim::Status st = zlib_.feed(raw.data(), raw.size(), m);
        raw.clear();
        raw.shrink_to_fit();
        if (st == ZlibSkim::Status::Partial) continue;
        if (st == ZlibSkim::Status::Error) { stats_.errors++; continue; }
        stats_.messages++;
        stats_.inflatedBytes += m.bytes;
        if (m.bytes > stats_.biggest) stats_.biggest = m.bytes;
        if (!m.ok) { stats_.errors++; continue; }
        if (m.op == 0) { if (passesThrough(m.type)) stats_.passed++; else if (m.type == "READY") stats_.reduced++; else stats_.dropped++; }
        else stats_.passed++;
        if (onEvent_ && m.op == 0 && (m.type == "MESSAGE_CREATE" || m.type == "CALL_CREATE")) onEvent_(m);
        const std::string text = synthesize(m);
        out.assign(text.begin(), text.end());
        isText = true;
        return net::RecvResult::Message;
    }
    return net::RecvResult::None;
}

} // namespace skim
} // namespace dv
