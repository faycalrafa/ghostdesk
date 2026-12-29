/* Tests for node self-check tier rules, persistence and local probes (Slice 14, R18). */
#include "services/gd_node_check.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void fill_ok(gd_check_item_t items[GD_CHECK_ITEMS]) {
    static const char *const ids[GD_CHECK_ITEMS] = {
        "disk", "memory", "metered", "master", "uplink", "program", "ports",
    };
    for (size_t i = 0; i < GD_CHECK_ITEMS; ++i) {
        items[i] = (gd_check_item_t){.ok = true};
        snprintf(items[i].id, sizeof(items[i].id), "%s", ids[i]);
        snprintf(items[i].value, sizeof(items[i].value), "ok");
    }
}

static void test_tier_table(void) {
    struct {
        const char *fail_id;
        bool masters;
        double mbit;
        gd_check_tier_t want;
    } cases[12] = {
        {NULL, true, 12.0, GD_TIER_FULL},
        {"disk", true, 12.0, GD_TIER_NONE},
        {"memory", true, 12.0, GD_TIER_NONE},
        {"metered", true, 12.0, GD_TIER_NONE},
        {"master", true, 12.0, GD_TIER_NONE},
        {"uplink", true, 0.9, GD_TIER_NONE},
        {NULL, true, 1.0, GD_TIER_CACHE},
        {NULL, true, 7.9, GD_TIER_CACHE},
        {NULL, true, 8.0, GD_TIER_FULL},
        {"program", true, 12.0, GD_TIER_CACHE},
        {"ports", true, 12.0, GD_TIER_CACHE},
        {"master", false, 0.0, GD_TIER_CACHE},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        gd_check_item_t items[GD_CHECK_ITEMS];
        fill_ok(items);
        if (cases[i].fail_id) {
            for (size_t k = 0; k < GD_CHECK_ITEMS; ++k) {
                if (strcmp(items[k].id, cases[i].fail_id) == 0) items[k].ok = false;
            }
        }
        gd_check_tier_t got = gd_node_check_tier(items, GD_CHECK_ITEMS, cases[i].masters, cases[i].mbit);
        assert(got == cases[i].want);
    }
}

static void test_save_load_and_damaged(const char *dir) {
    gd_check_result_t res = {
        .at_ms = 1700000000123LL,
        .wan = true,
        .tier = GD_TIER_FULL,
        .mbit = 14.5,
        .count = GD_CHECK_ITEMS,
    };
    snprintf(res.ip, sizeof(res.ip), "203.0.113.9");
    fill_ok(res.items);
    snprintf(res.items[4].value, sizeof(res.items[4].value), "14.5 Mbit/s");
    assert(gd_node_check_save(dir, &res));

    char path[512];
    snprintf(path, sizeof(path), "%s/check.json", dir);
    struct stat st;
    assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);

    gd_check_result_t loaded = {0};
    assert(gd_node_check_load(dir, &loaded));
    assert(loaded.at_ms == res.at_ms);
    assert(strcmp(loaded.ip, "203.0.113.9") == 0);
    assert(loaded.wan == true);
    assert(loaded.tier == GD_TIER_FULL);
    assert(loaded.count == GD_CHECK_ITEMS);
    assert(strcmp(loaded.items[4].id, "uplink") == 0);
    assert(strcmp(loaded.items[4].value, "14.5 Mbit/s") == 0);

    /* Damaged JSON counts as no check */
    FILE *f = fopen(path, "w");
    assert(f);
    fputs("{not valid json", f);
    fclose(f);
    assert(!gd_node_check_load(dir, &loaded));

    /* Wrong schema (missing items) counts as no check */
    f = fopen(path, "w");
    assert(f);
    fputs("{\"at\":1,\"ip\":\"\",\"wan\":false,\"tier\":\"none\",\"items\":[]}", f);
    fclose(f);
    assert(!gd_node_check_load(dir, &loaded));

    assert(unlink(path) == 0);
}

static void test_local_measures(const char *dir) {
    gd_check_item_t mem = {0}, disk = {0};
    gd_node_measure_memory(&mem);
    assert(strcmp(mem.id, "memory") == 0);
    assert(mem.value[0] != '\0');

    gd_node_measure_disk(dir, 50, &disk);
    assert(strcmp(disk.id, "disk") == 0);
    assert(disk.value[0] != '\0');
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s/check.tmp", dir);
    assert(access(tmp, F_OK) != 0);
}

int main(void) {
    char tmpl[] = "/tmp/test-node-check-XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir);
    test_tier_table();
    test_save_load_and_damaged(dir);
    test_local_measures(dir);
    rmdir(dir);
    puts("test_node_check: ok");
    return 0;
}
