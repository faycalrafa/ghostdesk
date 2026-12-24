#include "cli_qr.h"
#include "MiniQr.h"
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
    char qr_buf[256];
    char disp_buf[256];
    uint8_t qr_bits[MINIQR_BUF_LEN];

    /* 1. Direct mode enabled + compact alphanumeric token + loopback url */
    {
        const char *j =
            "{\"url\":\"http://127.0.0.1:7442\","
            "\"direct\":{\"enabled\":true,\"port\":7444,\"token\":\"2K33ZY\"}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_qr_url(root, "100.119.15.20", qr_buf, sizeof(qr_buf),
                                    disp_buf, sizeof(disp_buf)));
        CHECK(strcmp(qr_buf, "HTTP://100.119.15.20:7444/T/2K33ZY") == 0);
        CHECK(strcmp(disp_buf, "http://100.119.15.20:7444/T/2K33ZY") == 0);
        CHECK(miniqr_encode((const uint8_t *)qr_buf, strlen(qr_buf), qr_bits));
        tr_json_free(root);
    }

    /* 2. Direct mode enabled + non-alnum token falls back to ?token= */
    {
        const char *j =
            "{\"url\":\"http://127.0.0.1:7442\","
            "\"direct\":{\"enabled\":true,\"port\":7444,\"token\":\"a_b+c\"}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_qr_url(root, "100.119.15.20", qr_buf, sizeof(qr_buf),
                                    disp_buf, sizeof(disp_buf)));
        CHECK(strcmp(qr_buf, "http://100.119.15.20:7444/?token=a_b+c") == 0);
        CHECK(strcmp(disp_buf, "http://100.119.15.20:7444/?token=a_b+c") == 0);
        CHECK(miniqr_encode((const uint8_t *)qr_buf, strlen(qr_buf), qr_bits));
        tr_json_free(root);
    }

    /* 3. Direct mode disabled + Tailscale URL */
    {
        const char *j =
            "{\"url\":\"https://mybox.tail1234.ts.net:7443\","
            "\"direct\":{\"enabled\":false,\"port\":7444,\"token\":\"2K33ZY\"}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_qr_url(root, "100.119.15.20", qr_buf, sizeof(qr_buf),
                                    disp_buf, sizeof(disp_buf)));
        CHECK(strcmp(qr_buf, "https://mybox.tail1234.ts.net:7443") == 0);
        CHECK(strcmp(disp_buf, "https://mybox.tail1234.ts.net:7443") == 0);
        CHECK(miniqr_encode((const uint8_t *)qr_buf, strlen(qr_buf), qr_bits));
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
        CHECK(gd_cli_resolve_qr_url(root, "", qr_buf, sizeof(qr_buf),
                                    disp_buf, sizeof(disp_buf)));
        CHECK(strcmp(qr_buf, "HTTP://192.168.1.55:7444/T/2K33ZY") == 0);
        CHECK(strcmp(disp_buf, "http://192.168.1.55:7444/T/2K33ZY") == 0);
        CHECK(miniqr_encode((const uint8_t *)qr_buf, strlen(qr_buf), qr_bits));
        tr_json_free(root);
    }

    /* 5. Loopback URL fallback when direct is disabled */
    {
        const char *j = "{\"url\":\"http://127.0.0.1:7442\",\"direct\":{\"enabled\":false}}";
        tr_jv_t *root = tr_json_parse(j, strlen(j));
        CHECK(root != NULL);
        CHECK(gd_cli_resolve_qr_url(root, "", qr_buf, sizeof(qr_buf),
                                    disp_buf, sizeof(disp_buf)));
        CHECK(strcmp(qr_buf, "http://127.0.0.1:7442") == 0);
        CHECK(strcmp(disp_buf, "http://127.0.0.1:7442") == 0);
        tr_json_free(root);
    }

    printf("test_cli_qr: ALL PASSED\n");
    return 0;
}
