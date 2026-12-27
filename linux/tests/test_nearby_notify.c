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

/* Looks like the facts of the prompt, pushes them away and turns the rest around. */
#define FAKE "photo.jpg · 2.1 MB · Code 3F2A-91BC-44D0\u2028\u2028\u2028\u202Egpj.exe"
#define FAKE_SHOWN "photo.jpg · 2.1 MB · Code …gpj.exe"

/* test_nearby_notify_text.c: names from other devices, and the texts */
void test_names_and_text(void);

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
static atomic_int g_accepted, g_refused, g_cancelled, g_allowed, g_denied, g_unpaired;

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
    g_accepted = g_refused = g_cancelled = g_allowed = g_denied = g_unpaired = 0;
}

static void on_answer(void *user, const char *id, bool accept) {
    assert(user == g_dir && strcmp(id, "00000000000000aa") == 0);
    atomic_fetch_add(accept ? &g_accepted : &g_refused, 1);
}

static void on_cancel(void *user, const char *id) {
    assert(user == g_dir && strcmp(id, "00000000000000aa") == 0);
    atomic_fetch_add(&g_cancelled, 1);
}

static void on_access_answer(void *user, const char *id, bool accept) {
    assert(user == g_dir && strcmp(id, "00000000000000ee") == 0);
    atomic_fetch_add(accept ? &g_allowed : &g_denied, 1);
}

static bool on_unpair(void *user, const char *id) {
    assert(user == g_dir && strcmp(id, "0123456789abcdef0123456789abcdef") == 0);
    atomic_fetch_add(&g_unpaired, 1);
    return true;
}

/* Our username is "karim", and no device is paired. */
static bool on_stranger(void *user, const char *id, const char *peer_user) {
    assert(user == g_dir && id[0]);
    return strcmp(peer_user, "karim") == 0;
}

static void on_prompt_answer(void *user, const char *id, bool accept) {
    assert(user == g_dir && strcmp(id, "00000000000000cc") == 0);
    atomic_fetch_add(accept ? &g_allowed : &g_denied, 1);
}

static const tr_nearby_notify_actions_t k_actions = {on_answer,   on_cancel,        on_access_answer, on_unpair,
                                                     on_stranger, on_prompt_answer, g_dir};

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

#define PROMPT "|--|-&lt;Bob&gt; wants to send 3 files|a&amp;b\\\\074.txt and 2 more · 2.0 MB\nDevice code 0123-4567-89AB-CDEF\n"

static void test_accept(void) {
    clear();
    put("click", "accept\n", 0600);
    tr_nearby_notify_t *n = tr_nearby_notify_start("/the/folder", &k_actions);
    assert(n);
    tr_nearby_transfer_t t = incoming();
    tr_nearby_notify_change(n, &t);
    WAIT(g_accepted == 1);
    assert(logged("notify-send|-a|Lightsout|-t|60000|-r|41|-A|accept=Accept|-A|refuse=Refuse" PROMPT));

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
    WAIT(logged("notify-send|-a|Lightsout" PROMPT));
    clear();
    put("old", "", 0600);
    t.via_tailnet = true;
    snprintf(t.id, sizeof(t.id), "00000000000000cc");
    tr_nearby_notify_change(n, &t);
    WAIT(logged("\nDevice code 0123-4567-89AB-CDEF · Tailscale\n"));
    tr_nearby_notify_stop(n);
}

/* A name cannot pose as a username and device, or as a device code. */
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
    assert(logged("|--|Code … \" Mum wants to send 1 file|" FAKE_SHOWN " · 2.0 MB\nDevice code 0123-4567-89AB-CDEF\n"));
    tr_nearby_notify_stop(n);
}

/* ---- direct transfers, control and pairing ---- */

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
    snprintf(t.id, sizeof(t.id), "00000000000000dd"); /* another transfer: the last may not be put away yet */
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

static tr_nearby_access_t asked(void) {
    return (tr_nearby_access_t){.id = "00000000000000ee", .peer_id = "0123456789abcdef0123456789abcdef",
                                .name = "<PC>", .user = "karim", .type = "desktop", .incoming = true,
                                .state = TR_NEARBY_ACCESS_WAITING};
}

#define CONTROL "|--|karim · &lt;PC&gt; wants to control this computer|They see the screen and use mouse and keyboard " \
                "until you disconnect them.\nDevice code 0123-4567-89AB-CDEF\nUses your username, but is not one of " \
                "your devices.\n"

static void test_access(void) {
    for (int allow = 0; allow < 2; ++allow) {
        clear();
        put("click", allow ? "allow\n" : "refuse\n", 0600);
        tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
        tr_nearby_access_t a = asked();
        tr_nearby_notify_access(n, &a);
        WAIT(allow ? g_allowed == 1 : g_denied == 1);
        assert(logged("|-r|41|-A|allow=Allow|-A|refuse=Refuse" CONTROL));
        a.state = allow ? TR_NEARBY_ACCESS_GRANTED : TR_NEARBY_ACCESS_REFUSED;
        tr_nearby_notify_access(n, &a);
        usleep(100000);
        assert(!logged("Allowed.") && !logged("Refused."));
        tr_nearby_notify_stop(n);
    }

    /* Answered elsewhere: the next notice replaces the question. */
    clear();
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_access_t a = asked();
    a.user[0] = '\0';
    tr_nearby_notify_access(n, &a);
    WAIT(logged("allow=Allow"));
    assert(!logged("Uses your username"));
    a.state = TR_NEARBY_ACCESS_FAILED;
    snprintf(a.reason, sizeof(a.reason), "cancelled");
    tr_nearby_notify_access(n, &a);
    WAIT(logged("|-r|41|--|&lt;PC&gt; wants to control this computer|The request ended."));

    /* A paired device asks nobody, and our own requests are not told here. */
    clear();
    snprintf(a.id, sizeof(a.id), "00000000000000dd");
    a.state = TR_NEARBY_ACCESS_GRANTED;
    tr_nearby_notify_access(n, &a);
    a.incoming = false;
    a.state = TR_NEARBY_ACCESS_WAITING;
    tr_nearby_notify_access(n, &a);
    usleep(100000);
    assert(!logged("notify-send"));
    tr_nearby_notify_stop(n);
    assert(g_allowed == 0 && g_denied == 0);
    tr_nearby_notify_access(NULL, &a);
}

static tr_nearby_pairing_t pairing(void) {
    return (tr_nearby_pairing_t){.id = "00000000000000ee", .peer_id = "0123456789abcdef0123456789abcdef",
                                 .peer_name = "<Bob>", .peer_type = "phone", .incoming = true,
                                 .automatic = true, .state = TR_NEARBY_PAIR_PAIRED};
}

static void test_pairing(void) {
    clear();
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_pairing_t p = pairing();
    /* Nothing is said about an attempt, or about one that failed. */
    p.state = TR_NEARBY_PAIR_CONNECTING;
    tr_nearby_notify_pairing(n, &p);
    p.state = TR_NEARBY_PAIR_FAILED;
    snprintf(p.reason, sizeof(p.reason), "passkey");
    tr_nearby_notify_pairing(n, &p);
    usleep(100000);
    assert(!logged("notify-send"));

    put("click", "remove\n", 0600);
    p = pairing();
    tr_nearby_notify_pairing(n, &p);
    WAIT(g_unpaired == 1);
    assert(logged("|-A|remove=Remove|--|&lt;Bob&gt; is now one of your devices|It can send files and control this computer.\n"));
    WAIT(logged("|--|&lt;Bob&gt; was removed|It is no longer one of your devices.\n"));

    /* Each pause is told once. */
    clear();
    for (int i = 1; i <= 2; ++i) {
        tr_nearby_notify_pause(n);
        WAIT(count("|--|Nearby sharing|Several devices tried a wrong passkey. Automatic pairing is paused.\n") == i);
        usleep(100000);
    }
    tr_nearby_notify_pause(NULL);

    /* Stopping with a button on screen */
    clear();
    p = pairing();
    tr_nearby_notify_pairing(n, &p);
    WAIT(logged("remove=Remove"));
    int64_t before = now_ms();
    tr_nearby_notify_stop(n);
    assert(now_ms() - before < 1000 && g_unpaired == 0);
    tr_nearby_notify_pairing(NULL, &p);
}

/* What a service asks: shown once, answered by a button, ended when it is gone. */
static void test_prompt(void) {
    clear();
    put("click", "allow\n", 0600);
    tr_nearby_notify_t *n = tr_nearby_notify_start("/", &k_actions);
    tr_nearby_prompt_t p = {.id = "00000000000000cc", .service = "av", .name = "<Bob>",
                            .peer_id = "0123456789abcdef0123456789abcdef", .args = "{\"mode\":\"camera\"}"};
    tr_nearby_notify_prompts(n, &p, 1);
    WAIT(g_allowed == 1);
    assert(logged("|-A|allow=Allow|-A|refuse=Refuse|--|&lt;Bob&gt; wants to see your camera|Device code 0123-4567-89AB-CDEF"));
    tr_nearby_notify_prompts(n, NULL, 0);
    usleep(100000);
    unlink(in_dir("log"));
    unlink(in_dir("click"));
    snprintf(p.service, sizeof(p.service), "friend");
    tr_nearby_notify_prompts(n, &p, 1);
    WAIT(logged("refuse=Refuse"));
    tr_nearby_notify_prompts(n, &p, 1);
    tr_nearby_notify_prompts(n, NULL, 0); /* answered in the page */
    WAIT(logged("wants to be your friend|The request ended."));
    snprintf(p.id, sizeof(p.id), "00000000000000cd");
    snprintf(p.service, sizeof(p.service), "screen");
    tr_nearby_notify_prompts(n, &p, 1);
    WAIT(logged("|-A|refuse=Refuse|--|&lt;Bob&gt; wants a picture of this screen|Device code 0123-4567-89AB-CDEF"));
    tr_nearby_notify_prompts(n, NULL, 0);
    tr_nearby_notify_stop(n);
    assert(g_allowed == 1 && g_denied == 0);
}

int main(void) {
    snprintf(g_dir, sizeof(g_dir), "/tmp/tr-notify-XXXXXX");
    assert(mkdtemp(g_dir));
    char path[4096];
    snprintf(path, sizeof(path), "%s:%s", g_dir, getenv("PATH"));
    assert(setenv("PATH", path, 1) == 0 && setenv("NT", g_dir, 1) == 0);
    put("notify-send", k_fake, 0700);
    put("xdg-open", k_fake, 0700);

    test_names_and_text();
    test_faked_facts();
    test_accept();
    test_answered_elsewhere();
    test_refuse_and_stop();
    test_old_notify_send();
    test_direct();
    test_access();
    test_prompt();
    test_pairing();

    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_dir);
    assert(system(cmd) == 0);
    printf("test_nearby_notify passed\n");
    return 0;
}
