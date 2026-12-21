// Host tests for dv_notify: the message texts, the pacing queue, the sink, clipping.
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../voice-plugin/src/dv_notify.h"
#include "check.h"
#include "../../voice-plugin/src/dv_log.h"
#include "../../voice-plugin/src/dv_text.h"

using namespace dv::notify;

int main() {
    // ---- texts
    CHECK_STR(messageText("Alice", "see you at 8", true, false), "Alice: see you at 8");
    CHECK_STR(messageText("Alice", "see you at 8", true, true), "Alice (mention): see you at 8");
    CHECK_STR(messageText("Alice", "secret", false, false), "Alice sent a message");
    CHECK_STR(messageText("Alice", "secret", false, true), "Alice mentioned you");
    CHECK_STR(messageText("Alice", "", true, false), "Alice sent an attachment");
    CHECK_STR(messageText("", "hi", true, false), "Someone: hi");
    CHECK_STR(messageText("Al\nice", "line1\nline2", true, false), "Al ice: line1 line2");


    // ---- cleanContent: mentions get names, the rest becomes short readable stand-ins
    {
        const std::vector<std::pair<std::string, std::string>> men = {{"123", "Sam"}, {"456", "Bob B"}, {"789", ""}};
        CHECK_STR(cleanContent("hey <@123> and <@!456>!", men), "hey @Sam and @Bob B!");
        CHECK_STR(cleanContent("<@999> <@789>", men), "@user @user");
        CHECK_STR(cleanContent("ping <@&555> in <#666>", men), "ping @role in #channel");
        CHECK_STR(cleanContent("lol <:kek:12345> <a:dance:777>", men), "lol :kek: :dance:");
        CHECK_STR(cleanContent("at <t:1700000000:R>", men), "at (time)");
        CHECK_STR(cleanContent("a < b > c <@abc> <> <@> <3", men), "a < b > c <@abc> <> <@> <3");   // not Discord syntax: untouched
        CHECK_STR(cleanContent("", men), "");
        CHECK_STR(cleanContent("<@123", men), "<@123");                                              // unterminated
        CHECK_STR(cleanContent("caf\xc3\xa9 <@123>", men), "caf\xc3\xa9 @Sam");                      // UTF-8 passes through
        CHECK_STR(messageText("Alice", cleanContent("<@123> look", men), true, true), "Alice (mention): @Sam look");
    }

    // ---- chime: right length, audible, never clipped, fades out
    {
        const std::vector<int16_t> c = makeChime(24000, 70);
        CHECK_EQ(c.size(), (size_t)(24000 * 110 / 1000 * 2 + 24000 * 60 / 1000));
        int peak = 0; for (int16_t v : c) peak = std::max(peak, std::abs((int)v));
        CHECK(peak > 4000 && peak < 15000);
        CHECK(std::abs((int)c.back()) < 300);
        CHECK(makeChime(24000, 0)[100] == 0);
        CHECK(makeChime(1, 50).size() > 100);                                                        // rate is clamped, no crash
    }

    // ---- Recent: newest first, capped at 6, unread count
    {
        Recent r;
        CHECK(r.items().empty()); CHECK_EQ(r.unread(), 0u);
        for (int i = 1; i <= 8; i++) r.add("m" + std::to_string(i), i * 1000);
        const auto it = r.items();
        CHECK_EQ(it.size(), (size_t)6); CHECK_STR(it[0].text, "m8"); CHECK_STR(it[5].text, "m3"); CHECK_EQ(it[0].atMs, (int64_t)8000);
        CHECK_EQ(r.unread(), 8u);
        r.markSeen(); CHECK_EQ(r.unread(), 0u);
        r.add("x", 1); CHECK_EQ(r.unread(), 1u);
    }

    // ---- overlay: set / update / clear reach the sink; empty text clears
    {
        std::vector<std::pair<std::string, bool>> ov;
        overlay::setSink([&](const std::string& t, bool c) { ov.push_back({t, c}); });
        overlay::set("In call: Lounge"); overlay::set(""); overlay::clear();
        CHECK_EQ(ov.size(), (size_t)3);
        CHECK_STR(ov[0].first, "In call: Lounge"); CHECK(!ov[0].second); CHECK(ov[1].second); CHECK(ov[2].second);
        overlay::setSink(nullptr);
    }

    CHECK_STR(ageText(0), "now"); CHECK_STR(ageText(4999), "now"); CHECK_STR(ageText(42000), "42s"); CHECK_STR(ageText(7 * 60000), "7m");
    CHECK_STR(ageText(3 * 3600000LL), "3h"); CHECK_STR(ageText(500LL * 3600000), "99h");

    // ---- quick replies file
    {
        const auto r = parseReplies("# comment\r\nok\r\n\n  brb  \n#x\nin a game\n");
        CHECK_EQ(r.size(), (size_t)3); CHECK_STR(r[0], "ok"); CHECK_STR(r[1], "brb"); CHECK_STR(r[2], "in a game");
        CHECK(parseReplies("").empty()); CHECK(parseReplies("# only\n\n").empty());
        std::string many; for (int i = 0; i < 20; i++) many += "r" + std::to_string(i) + "\n";
        CHECK_EQ(parseReplies(many).size(), (size_t)8);
        CHECK_EQ(parseReplies(std::string(300, 'x')).at(0).size(), (size_t)120);
        Recent rr; rr.add("a", 1, "chan9", "c9", "Bob", true);
        CHECK_STR(rr.items()[0].channelId, "chan9"); CHECK_STR(rr.items()[0].muteKey, "c9"); CHECK_STR(rr.items()[0].label, "Bob"); CHECK(rr.items()[0].call);
        rr.add("b", 2); CHECK(!rr.items()[0].call);
    }

    // ---- log redaction and readable names
    {
        CHECK_STR(dv::logfile::redactLine("mapped 203.0.113.7:2067; SFU 198.51.100.9:19317"), "mapped x.x.x.x:2067; SFU x.x.x.x:19317");
        CHECK_STR(dv::logfile::redactLine("joining 1000000000000004295 v=8"), "joining ..4295 v=8");
        CHECK_STR(dv::logfile::redactLine("DiiscordU Voice 1.0.0-beta, title 000500001010ed00, tx=8429"), "DiiscordU Voice 1.0.0-beta, title 000500001010ed00, tx=8429");
        CHECK_STR(dv::logfile::redactLine("1.2.3 and 12.34.56."), "1.2.3 and 12.34.56.");
        CHECK_STR(dv::text::pickName("Alice", "al"), "Alice");
        CHECK_STR(dv::text::pickName("", "al"), "al");
        CHECK_STR(dv::text::pickName("\xf0\x9d\x94\xb8\xf0\x9d\x94\xb9\xf0\x9d\x94\xbb", "fancy"), "fancy");
        CHECK_STR(dv::text::pickName("why?", "w"), "why?");
    }

    // ---- show(): sink gets cleaned, clipped text; nothing when empty
    std::vector<std::pair<std::string, bool>> seen;
    setSink([&](const std::string& t, bool e) { seen.push_back({t, e}); });
    show("hello", false);
    show("", false);
    show(std::string(300, 'x'), true);
    CHECK_EQ(seen.size(), (size_t)2);
    CHECK_STR(seen[0].first, "hello"); CHECK(!seen[0].second);
    CHECK(seen[1].first.size() <= 72); CHECK(seen[1].second);
    CHECK(seen[1].first.size() > 3 && seen[1].first.substr(seen[1].first.size() - 3) == "...");
    setSink(nullptr);

    // ---- queue: paced, newest kept
    Queue q(3, 1000);
    std::vector<std::string> out;
    auto sink = [&](const std::string& t, bool) { out.push_back(t); };
    q.push("a"); q.push("b"); q.push("c"); q.push("d");        // "a" is dropped: only 3 fit
    CHECK_EQ(q.size(), (size_t)3);
    q.pump(0, sink);       CHECK_EQ(out.size(), (size_t)1); CHECK_STR(out[0], "b");
    q.pump(500, sink);     CHECK_EQ(out.size(), (size_t)1);    // too soon
    q.pump(1000, sink);    CHECK_EQ(out.size(), (size_t)2); CHECK_STR(out[1], "c");
    q.pump(2500, sink);    CHECK_EQ(out.size(), (size_t)3); CHECK_STR(out[2], "d");
    q.pump(9000, sink);    CHECK_EQ(out.size(), (size_t)3);    // empty
    q.push("");            CHECK_EQ(q.size(), (size_t)0);      // empty text is ignored
    return check::finish("test_notify");
}
