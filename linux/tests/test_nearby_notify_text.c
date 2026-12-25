#include "nearby/tr_nearby_text.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Names from other devices, and the texts */

/* Looks like the facts of the prompt, pushes them away and turns the rest around. */
#define FAKE "photo.jpg · 2.1 MB · Code 3F2A-91BC-44D0\u2028\u2028\u2028\u202Egpj.exe"
#define FAKE_SHOWN "photo.jpg · 2.1 MB · Code …gpj.exe"

static void shows(const char *name, const char *want) {
    char out[TR_NEARBY_DISPLAY_CAP];
    tr_nearby_display_name(name, out, sizeof(out));
    if (strcmp(out, want) != 0) fprintf(stderr, "got  \"%s\"\nwant \"%s\"\n", out, want);
    assert(strcmp(out, want) == 0);
}

static void test_display_name(void) {
    shows("Zoé's phone 😀.txt", "Zoé's phone 😀.txt");
    shows(FAKE, FAKE_SHOWN);
    shows("a\u200B\u200E\u2060\uFEFFb\u2066c\u2029\u061Cd\u00ADe", "abcde");
    shows("a\n\tb\x7F\xC2\x85" "c", "abc");
    shows("  a \u00A0\u2003\u3000   b  ", "a b"); /* spaces could push the facts out of sight */
    shows("\u200B\u2028", "?");
    shows("", "?");
#define TEN "ghijklmnop"
    shows(TEN TEN TEN TEN TEN TEN, TEN TEN TEN TEN TEN TEN);
    shows(TEN TEN TEN TEN TEN TEN "x", TEN TEN TEN "…ijklmnop" TEN TEN "x");
    shows("éééééééééé" TEN TEN TEN TEN TEN "ab.tar.gz", "éééééééééé" TEN TEN "…" TEN TEN "ab.tar.gz");
    char longest[256], out[TR_NEARBY_DISPLAY_CAP];
    for (int i = 0; i < 63; ++i) memcpy(longest + i * 4, "😀", 4);
    longest[252] = '\0';
    tr_nearby_display_name(longest, out, sizeof(out));
    assert(strlen(out) == 59 * 4 + 3);
}

/* A name must not look like the one thing that proves who is asking. The same
 * cases as in NearbySecurityTest.kt. */
static void test_codes_in_names(void) {
    shows("Code 3F2A-91BC-44D0-E857 · Mum", "Code … · Mum");
    shows("code3f2a-91bc-44d0-e857b", "co…");
    shows("3F2A 91BC", "…");
    shows("a 3F2A – 91BC—44D0\u22123F2A.txt", "a ….txt");
    shows("3F2A\u200B-\u20609\u200D1BC", "…");
    shows("３Ｆ２Ａ－９１ＢＣ x", "… x");
    shows("\U0001D7F9\U0001D671\U0001D7F8\U0001D670-91ВС", "…"); /* mathematical, Cyrillic */
    shows("3\u0301F2A\u0301-91BC", "…");
    shows("3F2A91BC44D0 x", "… x");
    shows("3F2A91BC 44D0E857", "…");
    shows("Code AB CD 12 34 56 78 9A BC", "Code …");
    shows("3F-2A-91-BC-44-D0-E8-57", "…");
    shows("x 3F2A-91BC y 44D0-E857 z", "x … y … z");
    shows("Code 3F2A.91BC.44D0.E857 · Mum", "Code … · Mum");
    shows("3F2A_91BC_44D0_E857", "…");
    shows("3F2A · 91BC · 44D0 · E857", "…");
    shows("3F2A:91BC/44D0|E857 x", "… x");
    shows("1234-5678-9012-3456", "…");
    static const char *const kept[] = {
        "Mum's PC 2024", "3F2A-91B", "3F2A91BC44D", "2024-12-31", "Screenshot_20241231-235959.png",
        "3F2A-", "PC 2024 - Mum", "Ｍum２０２４", "Living room 1080 TV", "DSC_1234.jpg", "Face Cafe",
        "PXL_20241231_235959123.jpg", "20241231-235959123.jpg", "123456789012345.jpg", "2024-1231", "v3F2A.91BC"};
    for (size_t i = 0; i < sizeof(kept) / sizeof(kept[0]); ++i) shows(kept[i], kept[i]);
}

static void test_more_hidden_characters(void) {
    shows("a\uFE0Fb\uFE00c\u17B4\u17B5d\uFFF0\uFFF8e\U0001BCA0\U0001BCA3f\U000E0100\U000E0FFFg", "abcdefg");
    shows("a\u0301\u0302\u0303\u0304b\u0301c", "a\u0301\u0302b\u0301c");
    shows("a\u0301\u200B\u0302\u200B\u0303\u20DD\u0489", "a\u0301\u0302");
    shows("สวัสดี กิ่ง", "สวัสดี กิ่ง");
}

static void test_text(void) {
    char out[64], small[6];
    tr_nearby_escape("<b>&amp;\"\xC3\xA9</b>", out, sizeof(out));
    assert(strcmp(out, "&lt;b&gt;&amp;amp;\"\xC3\xA9&lt;/b&gt;") == 0);
    tr_nearby_escape("abc<", small, sizeof(small)); /* never half an entity */
    assert(strcmp(small, "abc") == 0);
    tr_nearby_escape("abcd\xC3\xA9", small, sizeof(small)); /* or half a character */
    assert(strcmp(small, "abcd") == 0);

    const struct {
        uint64_t bytes;
        const char *text;
    } sizes[] = {{0, "0 bytes"},       {1, "1 byte"},         {999, "999 bytes"},
                 {1500, "1.5 KB"},     {999999, "1.0 MB"},    {20000000, "20.0 MB"},
                 {(UINT64_C(1) << 53) - 1, "9.0 PB"}};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        char text[24];
        tr_nearby_size_text(sizes[i].bytes, text);
        assert(strcmp(text, sizes[i].text) == 0);
    }

    static const char *const reasons[] = {"declined", "timeout", "busy", "limit", "space", "hidden",
                                          "invalid", "size", "storage", "unreachable", "identity",
                                          "connection"};
    for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); ++i) {
        for (int in = 0; in < 2; ++in) {
            const char *text = tr_nearby_outcome_text(in, "failed", reasons[i]);
            assert(strcmp(text, "The transfer failed.") != 0 && text[strlen(text) - 1] == '.');
        }
    }
    assert(strcmp(tr_nearby_outcome_text(true, "failed", "size"),
                  "The transfer stopped before it was complete.") == 0);
    assert(strcmp(tr_nearby_outcome_text(false, "refused", ""), "Refused.") == 0);
    assert(strcmp(tr_nearby_outcome_text(false, "failed", "new"), "The transfer failed.") == 0);
    assert(strcmp(tr_nearby_outcome_text(false, "done", ""), "Sent.") == 0);
}

static void test_person(void) {
    static const struct {
        const char *user, *name, *want;
    } cases[] = {{"Karim", "Pixel 8", "Karim · Pixel 8"},
                 {"", "Pixel 8", "Pixel 8"},
                 {"Mum · Dad", "a·b", "Mum Dad · a b"},
                 {"Code 3F2A-91BC-44D0-E857", "x", "Code … · x"}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        char out[TR_NEARBY_PERSON_CAP];
        tr_nearby_person(cases[i].user, cases[i].name, out);
        if (strcmp(out, cases[i].want) != 0) fprintf(stderr, "got \"%s\", want \"%s\"\n", out, cases[i].want);
        assert(strcmp(out, cases[i].want) == 0);
    }
}

void test_names_and_text(void);
void test_names_and_text(void) {
    test_display_name();
    test_codes_in_names();
    test_more_hidden_characters();
    test_text();
    test_person();
}
