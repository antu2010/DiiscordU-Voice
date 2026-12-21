// Host tests for dv_text.h (menu line helpers).
#include "../../voice-plugin/src/dv_text.h"
#include "check.h"

using namespace dv::text;

int main() {
    // cleanText: control characters and runs of spaces
    CHECK_STR(cleanText("  a\n\nb \t c  "), "a b c");
    CHECK_STR(cleanText(""), "");

    // displayText: what the console font cannot draw becomes one "?"
    CHECK_STR(displayText("Gaming"), "Gaming");
    CHECK_STR(displayText("Caf\xC3\xA9"), "Caf\xC3\xA9");                       // accents are fine
    CHECK_STR(displayText("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E room"), "? room"); // Japanese
    CHECK_STR(displayText("fun \xF0\x9F\x8E\xAE zone"), "fun ? zone");           // emoji
    CHECK_STR(displayText("\xF0\x9F\x8E\xAE \xF0\x9F\x8E\xAE"), "?");
    CHECK_STR(displayText("bad\xFF" "byte"), "bad?byte");                         // invalid UTF-8

    // clip: never longer than asked, never splits a character
    CHECK_STR(clip("short", 10), "short");
    CHECK_STR(clip("abcdefghij", 8), "abcde...");
    CHECK(clip("Caf\xC3\xA9" "Caf\xC3\xA9" "Caf\xC3\xA9", 9).size() <= 9);
    {
        const std::string c = clip("ab\xC3\xA9" "cdefghijk", 6);        // the cut would fall inside the 2-byte e-acute
        for (size_t i = 0; i < c.size(); i++) CHECK(!((unsigned char)c[i] >= 0x80 && i + 1 == c.size()));
    }

    // stepIndex wraps both ways
    CHECK_EQ(stepIndex(0, 1, 3), 1);
    CHECK_EQ(stepIndex(2, 1, 3), 0);
    CHECK_EQ(stepIndex(0, -1, 3), 2);
    CHECK_EQ(stepIndex(1, -10, 3), 0);
    CHECK_EQ(stepIndex(5, 1, 0), 0);

    // repeatStep: one step on the press, nothing until the delay, then every N frames
    CHECK(repeatStep(1));
    CHECK(!repeatStep(2));
    CHECK(!repeatStep(24));
    CHECK(repeatStep(28));
    CHECK(!repeatStep(29));
    CHECK(repeatStep(32));

    // marquee: fits -> unchanged; too long -> a window that moves with the clock
    CHECK_STR(marquee("short", 20, 0), "short");
    const std::string longText = "A very long server name that does not fit";
    const std::string w0 = marquee(longText, 12, 0);
    CHECK_EQ(w0.size(), (size_t)12);
    CHECK_STR(w0, longText.substr(0, 12));
    CHECK_STR(marquee(longText, 12, 1400), w0);          // still resting at the start (1.5 s)
    CHECK(marquee(longText, 12, 4000) != w0);            // moved on
    CHECK_STR(marquee(longText, 12, 4000), marquee(longText, 12, 4000));   // a pure function of the clock

    // scrollLine: counter first, arrows only while highlighted, always within the buffer
    const std::string a = scrollLine(2, 12, "Gaming", true, 0);
    CHECK_STR(a, "< 3/12  Gaming >");
    CHECK_STR(scrollLine(2, 12, "Gaming", false, 0), "3/12  Gaming");
    for (int64_t t = 0; t < 60000; t += 250) {
        CHECK(scrollLine(99, 120, longText + longText, true, t).size() <= kValueBytes);
        CHECK(scrollLine(0, 1, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", false, t).size() <= kValueBytes);
    }

    // call clock
    CHECK_STR(clock(5), "0:05");
    CHECK_STR(clock(125), "2:05");
    CHECK_STR(clock(3725), "1:02:05");
    return check::finish("test_text");
}
