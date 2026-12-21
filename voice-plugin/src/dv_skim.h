// dv_skim.h -- a memory-bounded front end for DiiscordU's Gateway.
//
// THE PROBLEM. A user account's first gateway message (READY) lists every server, channel, member, relationship and unread
// state: megabytes once inflated. DiiscordU inflates it into one string and parses that into a full JSON tree (discord::Gateway
// ::handle_message), fine for an app, not for a plugin with a few hundred KB to spare. The plugin needs from it exactly three
// strings: session_id, resume_gateway_url and user.id.
//
// THE FIX. SkimTransport wraps the real WebSocket (net::ITransport, the interface the Gateway already talks to):
//   * it inflates the zlib-stream itself, 8 KB at a time (ZlibSkim), and feeds the bytes straight into a streaming JSON
//     scanner (JsonScanner) that never builds a tree and never keeps more than a 16 KB copy of the "d" member;
//   * it hands the Gateway a SMALL text message instead of the big one: for READY a synthesized
//     {"op":0,"s":N,"t":"READY","d":{session_id, resume_gateway_url, user:{id}}}, for the few events the voice client needs
//     (VOICE_STATE_UPDATE, VOICE_SERVER_UPDATE, RESUMED) the original, and for everything else (messages, presence ...)
//     {"op":0,"s":N,"t":"<name>","d":null}. The sequence number is kept, so heartbeats and resuming stay correct.
// discord::Gateway is used completely unchanged: it already accepts text frames (is_text = true skips its own inflater).
//
// Peak memory while a READY of ANY size goes by: zlib's state (~40 KB) + an 8 KB buffer + the 16 KB "d" copy. The compressed
// message still arrives as one WebSocket message from net::WsClient (that class has no streaming interface), so one READY's
// compressed size (roughly a tenth of the inflated one) is the remaining spike. Host-tested: tests/host/test_skim.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "net/transport.h"   // from DiiscordU

struct z_stream_s;

namespace dv {
namespace skim {

// What one gateway message boils down to.
struct Message {
    bool ok = false;               // a complete, well-formed JSON object
    int op = -1;
    bool hasSeq = false;
    long long seq = 0;
    std::string type;              // "t" (empty for null)
    std::string d;                 // the raw "d" member, when it fitted in the cap
    bool dTooBig = false;
    std::string sessionId, resumeUrl, userId;   // READY: d.session_id, d.resume_gateway_url, d.user.id
    // Notifications (only filled for the events that carry them; never forwarded to the Gateway, see SkimTransport::setEventHandler):
    //   MESSAGE_CREATE: channel/guild id, type, content (first 400 bytes), author id/name, ids of the mentioned users, @everyone
    //   CALL_CREATE:    channel id, ids of the users it is ringing
    std::string channelId, guildId, content, authorId, authorName, authorGlobal;
    int msgType = 0;
    bool mentionEveryone = false;
    std::vector<std::string> mentionIds;        // at most kMaxIds
    std::vector<std::string> mentionNames;      // same length: the display name of each mentioned user (global name, else username; may be empty)
    std::vector<std::string> ringing;           // at most kMaxIds
    static constexpr size_t kMaxIds = 20;
    uint64_t bytes = 0;            // inflated size of the message
};

// Streaming JSON scanner for ONE gateway message: {"t":...,"s":...,"op":...,"d":...} in any member order.
class JsonScanner {
public:
    explicit JsonScanner(size_t dCap = 16 * 1024) : dCap_(dCap) { reset(); }
    void reset();
    void feed(const char* p, size_t n);
    bool finish(Message& out);     // false when the document was cut off or malformed (out.ok = false)

private:
    void beginString();
    void endString();
    void endPrimitive();
    bool wantString() const;
    void deliverString();
    void deliverPrimitive();
    void container(char open);
    void closeContainer();
    bool inMention() const { return depth_ == 4 && kind_[1] == 'o' && kind_[2] == 'o' && kind_[3] == 'a' && kind_[4] == 'o' && key_[1] == "d" && key_[2] == "mentions"; }

    static constexpr int kMaxDepth = 64;
    size_t dCap_;
    Message m_;
    int depth_ = 0;
    char kind_[kMaxDepth + 2];          // 'o' / 'a' per depth (1-based)
    bool expectKey_[kMaxDepth + 2];
    std::string mentionId_, mentionUser_, mentionGlobal_;   // the d.mentions[] element being read
    std::string key_[6];                // the member key being processed at depth 1..4
    bool inStr_ = false, esc_ = false, strKey_ = false, strCollect_ = false;
    int uSkip_ = 0;
    std::string str_;
    bool inPrim_ = false;
    std::string prim_;
    bool rec_ = false, dStarted_ = false;
    bool bad_ = false, done_ = false;
    uint64_t total_ = 0;
};

// Inflates Discord's zlib-stream frame by frame and scans each message as it comes out.
class ZlibSkim {
public:
    enum class Status { Partial, Complete, Error };
    ZlibSkim();
    ~ZlibSkim();
    ZlibSkim(const ZlibSkim&) = delete;
    ZlibSkim& operator=(const ZlibSkim&) = delete;

    void reset();                                     // a new connection: a new zlib context
    Status feed(const uint8_t* data, size_t len, Message& out);

    uint64_t maxMessageBytes() const { return maxMessage_; }
    static constexpr uint64_t kScanCap = 96ull * 1024 * 1024;   // beyond this a message is inflated but no longer scanned

private:
    bool init();
    z_stream_s* zs_ = nullptr;
    bool ok_ = false;
    uint8_t tail_[4] = {1, 1, 1, 1};
    JsonScanner scanner_;
    uint64_t maxMessage_ = 0;
    uint8_t out_[8192];
};

// The text the Gateway gets for a skimmed message (see the header comment).
std::string synthesize(const Message& m);
// The dispatch events passed through whole.
bool passesThrough(const std::string& eventName);

struct Stats {
    uint32_t messages = 0, passed = 0, reduced = 0, dropped = 0, errors = 0;
    uint64_t inflatedBytes = 0, biggest = 0;
};

// An ITransport that skims what comes in and forwards everything else to the transport it wraps.
class SkimTransport : public net::ITransport {
public:
    explicit SkimTransport(net::ITransport& inner) : inner_(inner) {}
    bool open(const std::string& url) override { zlib_.reset(); pending_.clear(); return inner_.open(url); }
    void close(int code = 1000) override { inner_.close(code); }
    bool is_open() const override { return inner_.is_open(); }
    bool send_text(const std::string& s) override { return inner_.send_text(s); }
    bool send_binary(const uint8_t* d, size_t n) override { return inner_.send_binary(d, n); }
    net::RecvResult recv(std::vector<uint8_t>& out, bool& isText) override;
    int close_code() const override { return inner_.close_code(); }
    // Called (on the thread that calls recv) with every MESSAGE_CREATE and CALL_CREATE that goes by, before the Gateway gets its
    // reduced {op,s,t,d:null} version. The Gateway itself is not involved, so notifications do not depend on how it dispatches.
    void setEventHandler(std::function<void(const Message&)> f) { onEvent_ = std::move(f); }
    const Stats& stats() const { return stats_; }

private:
    net::ITransport& inner_;
    ZlibSkim zlib_;
    std::function<void(const Message&)> onEvent_;
    std::vector<uint8_t> pending_;
    Stats stats_;
};

} // namespace skim
} // namespace dv
