#include "cli_link.h"
#include "tr_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (%s:%d)\n", #cond, __FILE__, __LINE__); \
        return 1; \
    } \
} while (0)

int main(void) {
    char link[256];

    /* 1. Direct mode enabled + compact alphanumeric token + loopback url */
    {
        const char *j =
            "{\"url\":\"http://127.0.0.1:7442\","
            "\"direct\":{\"enabled\":true,\"port\":7444,\"token\":\"2K33ZY\"}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_link(root, "100.119.15.20", link, sizeof(link)));
        CHECK(strcmp(link, "http://100.119.15.20:7444/T/2K33ZY") == 0);
        tr_json_free(root);
    }

    /* 2. Direct mode enabled + non-alnum token falls back to ?token= */
    {
        const char *j =
            "{\"url\":\"http://127.0.0.1:7442\","
            "\"direct\":{\"enabled\":true,\"port\":7444,\"token\":\"a_b+c\"}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_link(root, "100.119.15.20", link, sizeof(link)));
        CHECK(strcmp(link, "http://100.119.15.20:7444/?token=a_b+c") == 0);
        tr_json_free(root);
    }

    /* 3. Direct mode disabled + Tailscale URL */
    {
        const char *j =
            "{\"url\":\"https://mybox.tail1234.ts.net:7443\","
            "\"direct\":{\"enabled\":false,\"port\":7444,\"token\":\"2K33ZY\"}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_link(root, "100.119.15.20", link, sizeof(link)));
        CHECK(strcmp(link, "https://mybox.tail1234.ts.net:7443") == 0);
        tr_json_free(root);
    }

    /* 4. Direct mode enabled + empty preferred_ip falls back to lan[0].ip */
    {
        const char *j =
            "{\"url\":\"http://127.0.0.1:7442\","
            "\"lan\":[{\"ip\":\"192.168.1.55\"}],"
            "\"direct\":{\"enabled\":true,\"port\":7444,\"token\":\"2K33ZY\"}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_link(root, "", link, sizeof(link)));
        CHECK(strcmp(link, "http://192.168.1.55:7444/T/2K33ZY") == 0);
        tr_json_free(root);
    }

    /* 5. Loopback URL fallback when direct is disabled */
    {
        const char *j = "{\"url\":\"http://127.0.0.1:7442\",\"direct\":{\"enabled\":false}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_link(root, "", link, sizeof(link)));
        CHECK(strcmp(link, "http://127.0.0.1:7442") == 0);
        tr_json_free(root);
    }

    printf("test_cli_link: ALL PASSED\n");
    return 0;
}
