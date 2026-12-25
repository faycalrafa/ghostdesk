#include "nearby/tr_nearby_notify.h"
#include "nearby/tr_nearby_text.h"

#undef NDEBUG
#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define WAIT(cond) \
    for (int i_ = 0; !(cond); ++i_, usleep(10000)) assert(i_ < 1000)

/* Stands in for notify-send and xdg-open. Every call becomes one line of $NT/log,
 * arguments between bars. With buttons, it prints $NT/click or waits. */
static const char k_fake[] =
    "#!/bin/sh\n"
    "line=\"${0##*/}\"; buttons=; id=\n"
    "for a in \"$@\"; do\n"
    "  line=\"$line|$a\"\n"
    "  case $a in *=*) buttons=1;; -p) id=1;; --) break;; esac\n"
    "done\n"
    "while [ \"$1\" != -- ] && [ $# -gt 0 ]; do shift; done\n"
    "[ $# -gt 0 ] && line=\"$line|$2|$3\"\n"
    "printf '%s\\n' \"$line\" >> \"$NT/log\"\n"
    "[ -e \"$NT/old\" ] && [ \"${line#*|-t}\" != \"$line\" ] && exit 1\n"
    "[ -n \"$id\" ] && echo 41\n"
    "[ -n \"$buttons\" ] || exit 0\n"
    "[ -e \"$NT/click\" ] && exec cat \"$NT/click\"\n"
    "exec sleep 30\n";

static char g_dir[64], g_log[65536];
static atomic_int g_accepted, g_refused, g_cancelled, g_matched, g_differed, g_unpaired;

static const char *in_dir(const char *leaf) {
    static char path[128];
    snprintf(path, sizeof(path), "%s/%s", g_dir, leaf);
    return path;
}

static void put(const char *leaf, const char *text, mode_t mode) {
    FILE *f = fopen(in_dir(leaf), "w");
    assert(f && fputs(text, f) >= 0 && fclose(f) == 0 && chmod(in_dir(leaf), mode) == 0);
}

static bool logged(const char *text) {
    FILE *f = fopen(in_dir("log"), "r");
    size_t len = f ? fread(g_log, 1, sizeof(g_log) - 1, f) : 0;
    if (f) fclose(f);
    g_log[len] = '\0';
    return strstr(g_log, text) != NULL;
}

static void clear(void) {
    unlink(in_dir("log"));
    unlink(in_dir("click"));
    unlink(in_dir("old"));
    g_accepted = g_refused = g_cancelled = g_matched = g_differed = g_unpaired = 0;
}

static void on_answer(void *user, const char *id, bool accept) {
    assert(user == g_dir && strcmp(id, "00000000000000aa") == 0);
    atomic_fetch_add(accept ? &g_accepted : &g_refused, 1);
}

static void on_cancel(void *user, const char *id) {
    assert(user == g_dir && strcmp(id, "00000000000000aa") == 0);
    atomic_fetch_add(&g_cancelled, 1);
}

static void on_pair_answer(void *user, const char *id, bool match) {
    assert(user == g_dir && strcmp(id, "00000000000000ee") == 0);
    atomic_fetch_add(match ? &g_matched : &g_differed, 1);
}

static atomic_bool g_again; /* there is a passkey */
static bool on_unpair(void *user, const char *id) {
    assert(user == g_dir && strcmp(id, "0123456789abcdef0123456789abcdef") == 0);
    atomic_fetch_add(&g_unpaired, 1);
    return g_again;
}

static const tr_nearby_notify_actions_t k_actions = {on_answer, on_cancel, on_pair_answer, on_unpair, g_dir};

static tr_nearby_transfer_t incoming(void) {
    return (tr_nearby_transfer_t){.id = "00000000000000aa", .incoming = true, .peer_name = "-<Bob>",
                                  .peer_id = "0123456789abcdef0123456789abcdef", .peer_type = "phone",
                                  .file = "a&b\\074.txt", .count = 3, .total = 2000000};
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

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

#define PROMPT "|--|A nearby device wants to send 3 files|Code 0123-4567-89AB-CDEF · 2.0 MB · \"-&lt;Bob&gt;\" · a&amp;b\\\\074.txt and 2 more\n"

static void test_accept(void) {
    clear();
    put("click", "accept\n", 0600);
    tr_nearby_notify_t *n = tr_nearby_notify_start("/the/folder", &k_actions);
    assert(n);
    tr_nearby_transfer_t t = incoming();
    tr_nearby_notify_change(n, &t);
    WAIT(g_accepted == 1);
    assert(logged("notify-send|-a|GhostDesk|-t|60000|-r|41|-A|accept=Accept|-A|refuse=Refuse" PROMPT));

    t.state = TR_NEARBY_ACTIVE;
    for (t.done = 0; !logged("|-r|41|-h|int:value:"); t.done += 1000) {
        assert(t.done < t.total);
        tr_nearby_notify_change(n, &t);
        usleep(10000);
    }
    assert(logged("|-p|-h|int:value:") && logged("|--|Receiving 3 files from -&lt;Bob&gt;|"));

    put("click", "open\n", 0600);
    t.state = TR_NEARBY_DONE;
    t.done = t.total;
    tr_nearby_notify_change(n, &t);
    WAIT(logged("xdg-open|/the/folder"));
    assert(logged("|-r|41|-A|open=Open folder|--|Received 3 files from -&lt;Bob&gt;|"));
    tr_nearby_notify_stop(n);
    assert(g_refused == 0);
}

/* Answered in the panel: the prompt ends and the next notice replaces it. */
static void test_answered_elsewhere(void) {
    clear();
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_transfer_t t = incoming(), other = incoming();
    snprintf(other.id, sizeof(other.id), "00000000000000bb");
    tr_nearby_notify_change(n, &t);
    WAIT(logged("refuse=Refuse"));
    /* A waiting prompt never holds up another transfer. */
    other.incoming = false;
    other.state = TR_NEARBY_FAILED;
    snprintf(other.reason, sizeof(other.reason), "connection");
    tr_nearby_notify_change(n, &other);
    WAIT(logged("|--|Files were not sent to -&lt;Bob&gt;|The connection was lost."));
    t.state = TR_NEARBY_REFUSED;
    snprintf(t.reason, sizeof(t.reason), "declined");
    tr_nearby_notify_change(n, &t);
    WAIT(logged("|-r|41|--|Files from -&lt;Bob&gt; were not received|The request was refused."));
    tr_nearby_notify_stop(n);
    assert(g_accepted == 0 && g_refused == 0);
}

static void test_refuse_and_stop(void) {
    clear();
    put("click", "refuse\n", 0600);
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_transfer_t t = incoming();
    tr_nearby_notify_change(n, &t);
    WAIT(g_refused == 1);
    t.state = TR_NEARBY_REFUSED;
    snprintf(t.reason, sizeof(t.reason), "declined");
    tr_nearby_notify_change(n, &t);
    usleep(100000);
    assert(!logged("were not received")); /* the user just did that */

    unlink(in_dir("click"));
    t = incoming();
    for (int i = 0; i < 3; ++i) { /* stopping with prompts on screen */
        t.id[0] = (char)('1' + i);
        tr_nearby_notify_change(n, &t);
    }
    usleep(200000);
    int64_t before = now_ms();
    tr_nearby_notify_stop(n);
    assert(now_ms() - before < 1000);
    assert(g_refused == 1 && g_accepted == 0);
    tr_nearby_notify_change(NULL, &t);
    tr_nearby_notify_stop(NULL);
}

/* An old notify-send knows neither -p nor -A: a plain notice remains. */
static void test_old_notify_send(void) {
    clear();
    put("old", "", 0600);
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_transfer_t t = incoming();
    tr_nearby_notify_change(n, &t);
    WAIT(logged("notify-send|-a|GhostDesk" PROMPT));
    clear();
    put("old", "", 0600);
    t.via_tailnet = true;
    snprintf(t.id, sizeof(t.id), "00000000000000cc");
    tr_nearby_notify_change(n, &t);
    WAIT(logged("|Code 0123-4567-89AB-CDEF · Tailscale · 2.0 MB · \"-&lt;Bob&gt;\" · "));
    tr_nearby_notify_stop(n);
}

/* The real code and size come before anything the sender chose. */
static void test_faked_facts(void) {
    clear();
    put("click", "refuse\n", 0600);
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_transfer_t t = incoming();
    snprintf(t.file, sizeof(t.file), "%s", FAKE);
    snprintf(t.peer_name, sizeof(t.peer_name), "Code 3F2A-91BC-44D0-E857 \u2028\u202E\" · Mum");
    t.count = 1;
    tr_nearby_notify_change(n, &t);
    WAIT(g_refused == 1);
    assert(logged("|--|A nearby device wants to send 1 file|Code 0123-4567-89AB-CDEF · 2.0 MB · \"Code … ' · Mum\" · " FAKE_SHOWN "\n"));
    tr_nearby_notify_stop(n);
}

/* ---- direct transfers and pairing ---- */

static int count(const char *text) {
    int n = 0;
    (void)logged(text);
    for (const char *p = g_log; (p = strstr(p, text)); ++p) n++;
    return n;
}

static void test_direct(void) {
    clear();
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_transfer_t t = incoming();
    t.state = TR_NEARBY_ACTIVE;
    t.done = 500000;
    int64_t before = now_ms();
    tr_nearby_notify_change(n, &t); /* never waited, so this comes from a paired device */
    WAIT(logged("|-t|60000|-r|41|-h|int:value:25|-A|cancel=Cancel|--|Receiving 3 files from -&lt;Bob&gt;|25% · 500.0 KB of 2.0 MB\n"));
    assert(now_ms() - before < 900);
    /* The button stays while nothing moves, and follows what does. */
    WAIT(count("cancel=Cancel") >= 2);
    t.done = 1000000;
    tr_nearby_notify_change(n, &t);
    WAIT(logged("int:value:50|-A|cancel=Cancel"));
    put("click", "cancel\n", 0600);
    WAIT(g_cancelled == 1);
    unlink(in_dir("click"));
    tr_nearby_notify_change(n, &t); /* progress that was on its way does not bring it back */
    int shown = count("Receiving");
    t.state = TR_NEARBY_CANCELLED;
    tr_nearby_notify_change(n, &t);
    WAIT(logged("|--|Files from -&lt;Bob&gt; were not received|The transfer was cancelled."));
    assert(count("Receiving") == shown);

    /* A result ends the wait for a click and takes its place. */
    clear();
    t.state = TR_NEARBY_ACTIVE;
    tr_nearby_notify_change(n, &t);
    WAIT(logged("cancel=Cancel"));
    t.state = TR_NEARBY_DONE;
    before = now_ms();
    tr_nearby_notify_change(n, &t);
    WAIT(logged("|-r|41|-A|open=Open folder|--|Received 3 files from"));
    assert(now_ms() - before < 1500);
    tr_nearby_notify_stop(n);
    assert(g_cancelled == 0);

    /* No service that understands buttons: no endless attempts either. */
    clear();
    put("old", "", 0600);
    put("click", "x\n", 0600);
    n = tr_nearby_notify_start("/", &k_actions);
    t.state = TR_NEARBY_ACTIVE;
    tr_nearby_notify_change(n, &t);
    WAIT(logged("cancel=Cancel"));
    usleep(300000);
    assert(count("notify-send|") == 2 && g_cancelled == 0);
    tr_nearby_notify_stop(n);
}

static tr_nearby_pairing_t pairing(void) {
    return (tr_nearby_pairing_t){.id = "00000000000000ee", .peer_id = "0123456789abcdef0123456789abcdef",
                                 .peer_name = "<Bob> Code 3F2A-91BC-44D0-E857\"", .peer_type = "phone",
                                 .incoming = true, .state = TR_NEARBY_PAIR_COMPARE, .number = "012 345"};
}

#define COMPARE "|-r|41|-A|match=They match|-A|refuse=Refuse|--|Pair with a nearby device?|" \
                "Number 012 345 · Code 0123-4567-89AB-CDEF · \"&lt;Bob&gt; Code …'\"\n"

static void test_pairing(void) {
    clear();
    put("click", "match\n", 0600);
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_pairing_t p = pairing();
    tr_nearby_notify_pairing(n, &p);
    WAIT(g_matched == 1);
    assert(logged(COMPARE));
    p.state = TR_NEARBY_PAIR_CONFIRMED;
    tr_nearby_notify_pairing(n, &p);
    usleep(100000);
    assert(!logged("Waiting for"));
    put("click", "remove\n", 0600);
    p.state = TR_NEARBY_PAIR_PAIRED;
    tr_nearby_notify_pairing(n, &p);
    WAIT(g_unpaired == 1);
    assert(logged("|-A|remove=Remove|--|&lt;Bob&gt; Code …\" is now paired|Code 0123-4567-89AB-CDEF · "));
    usleep(100000);
    assert(!logged("no longer paired"));

    /* Removing alone does not keep out somebody who knows the passkey. */
    clear();
    put("click", "remove\n", 0600);
    g_again = true;
    p.number[0] = '\0';
    tr_nearby_notify_pairing(n, &p);
    WAIT(logged("|--|&lt;Bob&gt; Code …\" is no longer paired|It can pair again with your passkey. Change that too to keep it out.\n"));
    assert(g_unpaired == 1);
    g_again = false;

    /* Each pause is told once. */
    clear();
    for (int i = 1; i <= 2; ++i) {
        tr_nearby_notify_pause(n);
        WAIT(count("|--|Nearby sharing|Someone typed a wrong passkey several times. Pairing by passkey is paused.\n") == i);
        usleep(100000);
    }
    tr_nearby_notify_pause(NULL);

    /* Refused with the button: nothing to tell. */
    clear();
    put("click", "refuse\n", 0600);
    p = pairing();
    tr_nearby_notify_pairing(n, &p);
    WAIT(g_differed == 1);
    p.state = TR_NEARBY_PAIR_FAILED;
    snprintf(p.reason, sizeof(p.reason), "declined");
    tr_nearby_notify_pairing(n, &p);
    usleep(100000);
    assert(!logged("Not paired"));

    /* Confirmed elsewhere, then refused by the other owner */
    clear();
    p = pairing();
    tr_nearby_notify_pairing(n, &p);
    WAIT(logged("match=They match"));
    p.state = TR_NEARBY_PAIR_CONFIRMED;
    tr_nearby_notify_pairing(n, &p);
    WAIT(logged("|-r|41|--|Pair with a nearby device?|Confirmed here. Waiting for the other device."));
    p.state = TR_NEARBY_PAIR_FAILED;
    snprintf(p.reason, sizeof(p.reason), "declined");
    tr_nearby_notify_pairing(n, &p);
    WAIT(logged("|-r|41|--|Not paired with &lt;Bob&gt; Code …\"|Pairing was refused."));

    /* Our own request failed before there was a number: whoever asked sees that already. */
    clear();
    p.incoming = false;
    p.state = TR_NEARBY_PAIR_CONNECTING;
    tr_nearby_notify_pairing(n, &p);
    p.state = TR_NEARBY_PAIR_FAILED;
    tr_nearby_notify_pairing(n, &p);
    usleep(100000);
    assert(!logged("notify-send"));

    /* Stopping with a number on screen */
    p = pairing();
    tr_nearby_notify_pairing(n, &p);
    WAIT(logged("match=They match"));
    int64_t before = now_ms();
    tr_nearby_notify_stop(n);
    assert(now_ms() - before < 1000 && g_matched == 0 && g_differed == 0 && g_unpaired == 0);
    tr_nearby_notify_pairing(NULL, &p);
}

int main(void) {
    snprintf(g_dir, sizeof(g_dir), "/tmp/tr-notify-XXXXXX");
    assert(mkdtemp(g_dir));
    char path[4096];
    snprintf(path, sizeof(path), "%s:%s", g_dir, getenv("PATH"));
    assert(setenv("PATH", path, 1) == 0 && setenv("NT", g_dir, 1) == 0);
    put("notify-send", k_fake, 0700);
    put("xdg-open", k_fake, 0700);

    test_display_name();
    test_codes_in_names();
    test_more_hidden_characters();
    test_text();
    test_faked_facts();
    test_accept();
    test_answered_elsewhere();
    test_refuse_and_stop();
    test_old_notify_send();
    test_direct();
    test_pairing();

    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_dir);
    assert(system(cmd) == 0);
    printf("test_nearby_notify passed\n");
    return 0;
}
