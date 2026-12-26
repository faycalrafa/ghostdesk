#include "host/tr_ota.h"
#include "util/gd_service.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

static int test_parse_manifest(void) {
    const char *json =
        "{"
        "  \"version\": \"1.2.0\","
        "  \"releaseUrl\": \"https://github.com/faycalrafa/ghostdesk/releases/tag/v1.2.0\","
        "  \"notes\": \"OTA test release\","
        "  \"platforms\": {"
        "    \"linux-amd64\": {"
        "      \"url\": \"https://github.com/faycalrafa/ghostdesk/releases/download/v1.2.0/ghostdesk-ota_1.2.0_amd64.tar.gz\","
        "      \"sha256\": \"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\""
        "    }"
        "  }"
        "}";
    tr_update_info_t info;
    CHECK(gd_ota_parse_manifest(json, strlen(json), "1.1.0", "linux-amd64", &info));
    CHECK(info.available == true);
    CHECK(strcmp(info.latest, "1.2.0") == 0);
    CHECK(strstr(info.pkg_url, "ghostdesk-ota_1.2.0_amd64.tar.gz") != NULL);

    /* Same version => not available */
    CHECK(gd_ota_parse_manifest(json, strlen(json), "1.2.0", "linux-amd64", &info));
    CHECK(info.available == false);

    /* Missing platform => not available */
    CHECK(gd_ota_parse_manifest(json, strlen(json), "1.1.0", "linux-arm64", &info));
    CHECK(info.available == false);

    /* Invalid sha256 => rejected */
    const char *bad_sha =
        "{\"version\":\"1.3.0\",\"platforms\":{\"linux-amd64\":{"
        "\"url\":\"https://github.com/faycalrafa/ghostdesk/releases/download/v1.3.0/a.tar.gz\","
        "\"sha256\":\"short\"}}}";
    CHECK(gd_ota_parse_manifest(bad_sha, strlen(bad_sha), "1.1.0", "linux-amd64", &info));
    CHECK(info.available == false);
    return 0;
}

static int test_sha256_file(void) {
    char tmpl[] = "/tmp/gd_ota_sha_XXXXXX";
    int fd = mkstemp(tmpl);
    CHECK(fd >= 0);
    const char *msg = "abc";
    CHECK(write(fd, msg, 3) == 3);
    close(fd);

    char hex[65] = {0};
    CHECK(gd_ota_sha256_file(tmpl, hex) == 0);
    (void)unlink(tmpl);
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    return 0;
}

static int test_reexec_decision(void) {
    char base[] = "/tmp/gd_ota_reexec_XXXXXX";
    CHECK(mkdtemp(base) != NULL);

    char vdir[PATH_MAX], ver_p[PATH_MAX], exe_p[PATH_MAX], cur_p[PATH_MAX], target[PATH_MAX];
    snprintf(vdir, sizeof(vdir), "%s/v1.2.0", base);
    snprintf(ver_p, sizeof(ver_p), "%s/VERSION", vdir);
    snprintf(exe_p, sizeof(exe_p), "%s/ghostdesk", vdir);
    snprintf(cur_p, sizeof(cur_p), "%s/current", base);

    CHECK(mkdir(vdir, 0755) == 0);
    FILE *vf = fopen(ver_p, "w");
    CHECK(vf != NULL);
    fputs("1.2.0\n", vf);
    fclose(vf);

    FILE *ef = fopen(exe_p, "w");
    CHECK(ef != NULL);
    fputs("#!/bin/sh\nexit 0\n", ef);
    fclose(ef);
    CHECK(chmod(exe_p, 0755) == 0);
    CHECK(symlink("v1.2.0", cur_p) == 0);

    CHECK(gd_ota_should_reexec(base, "1.1.0", "/usr/bin/ghostdesk", target, sizeof(target)) == true);
    CHECK(strstr(target, "v1.2.0/ghostdesk") != NULL);
    CHECK(gd_ota_should_reexec(base, "1.2.0", "/usr/bin/ghostdesk", target, sizeof(target)) == false);
    CHECK(gd_ota_should_reexec(base, "1.1.0", exe_p, target, sizeof(target)) == false);

    /* Ensure child processes do not inherit GHOSTDESK_NO_OTA_REEXEC after re-exec. */
    CHECK(setenv("GHOSTDESK_NO_OTA_REEXEC", "1", 1) == 0);
    char *dummy_argv[] = { (char *)"ghostdesk", NULL };
    gd_ota_maybe_reexec(1, dummy_argv, "1.2.0");
    CHECK(getenv("GHOSTDESK_NO_OTA_REEXEC") == NULL);

    (void)unlink(cur_p);
    (void)unlink(exe_p);
    (void)unlink(ver_p);
    (void)rmdir(vdir);
    (void)rmdir(base);
    return 0;
}

/* The program an update installs starts through the service. */
static int test_updated_program_uses_service(void) {
    char base[PATH_MAX], exe[PATH_MAX + 32];
    CHECK(unsetenv("GHOSTDESK_OTA_DIR") == 0 && unsetenv("XDG_DATA_HOME") == 0);
    CHECK(setenv("HOME", "/home/u", 1) == 0);
    CHECK(gd_ota_base_dir(base, sizeof(base)));
    snprintf(exe, sizeof(exe), "%s/v2.0.0/ghostdesk", base);
    CHECK(gd_service_wants(0, NULL, exe, true));
    return 0;
}

int main(void) {
    if (test_updated_program_uses_service() != 0) return 1;
    if (test_parse_manifest() != 0) return 1;
    if (test_sha256_file() != 0) return 1;
    if (test_reexec_decision() != 0) return 1;
    printf("test_ota: OK\n");
    return 0;
}
