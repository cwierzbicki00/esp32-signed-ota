/* SPDX-License-Identifier: Apache-2.0 */
/* Host tests for the update decisions. Built with address and undefined-behavior checks. */
#include <stdio.h>
#include <string.h>
#include "signed_ota_policy.h"

static int s_failed, s_checks;
#define CHECK(x) do { s_checks++; if (!(x)) { s_failed++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static bool parse(const char *json, signed_ota_manifest_t *m)
{
    return signed_ota_manifest_parse(json, strlen(json), m);
}

#define GOOD(p, v, u, r) "{\"product\":" p ",\"version\":" v ",\"url\":" u ",\"rollout\":" r "}"
#define P "\"demo-device\""
#define V "\"1.2.3\""
#define U "\"https://h/x.bin\""

int main(void)
{
    signed_ota_manifest_t m;
    bool newer;

    CHECK(parse(GOOD(P, V, U, "100"), &m));
    CHECK(strcmp(m.product, "demo-device") == 0 && strcmp(m.version, "1.2.3") == 0 && m.rollout == 100);
    CHECK(parse(GOOD(P, V, U, "0"), &m) && m.rollout == 0);
    CHECK(!parse("", &m));
    CHECK(!parse("[]", &m));
    CHECK(!parse("{\"product\":\"demo-device\"", &m));
    CHECK(!parse(GOOD("7", V, U, "100"), &m));
    CHECK(!parse(GOOD(P, "\"\"", U, "100"), &m));
    CHECK(!parse(GOOD(P, V, "\"http://h/x.bin\"", "100"), &m));
    CHECK(!parse(GOOD(P, V, U, "101"), &m));
    CHECK(!parse(GOOD(P, V, U, "-1"), &m));
    CHECK(!parse(GOOD(P, V, U, "\"50\""), &m));
    CHECK(!parse("{\"product\":\"demo-device\",\"version\":\"1.2.3\",\"url\":\"https://h/x.bin\"}", &m));
    /* 31 characters fit in the 32 byte version field, 32 do not. */
    CHECK(parse(GOOD(P, "\"1234567890123456789012345678901\"", U, "1"), &m));
    CHECK(!parse(GOOD(P, "\"12345678901234567890123456789012\"", U, "1"), &m));

    CHECK(signed_ota_version_is_newer("1.0.1", "1.0.0", &newer) && newer);
    CHECK(signed_ota_version_is_newer("1.10.0", "1.9.9", &newer) && newer);
    CHECK(signed_ota_version_is_newer("2.0.0", "1.99.99", &newer) && newer);
    CHECK(signed_ota_version_is_newer("1.0.0", "1.0.0", &newer) && !newer);
    CHECK(signed_ota_version_is_newer("1.0.0", "2.0.0", &newer) && !newer);
    const char *bad[] = {"", "1", "1.0", "1.0.0.0", "1.0.0-rc1", "v1.0.0", "1..0", " 1.0.0", "1.0.1234567", "-1.0.0"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(!signed_ota_version_is_newer(bad[i], "1.0.0", &newer) && !newer);
        CHECK(!signed_ota_version_is_newer("1.0.0", bad[i], &newer) && !newer);
    }

    /* A 10 percent rollout must reach close to 10 percent of consecutive MACs. */
    int in = 0;
    for (int i = 0; i < 10000; i++) {
        uint8_t mac[6] = {0x54, 0x32, 0x04, 0x01, (uint8_t)(i >> 8), (uint8_t)i};
        unsigned bucket = signed_ota_rollout_bucket(mac, "1.2.3");
        CHECK(bucket < 100 && bucket == signed_ota_rollout_bucket(mac, "1.2.3"));
        in += bucket < 10;
    }
    CHECK(in > 850 && in < 1150);
    printf("10%% rollout reached %d of 10000 devices\n", in);

    const uint8_t mac[6] = {1, 2, 3, 4, 5, 6};
    CHECK(parse(GOOD(P, V, U, "100"), &m));
    CHECK(signed_ota_decide(&m, "demo-device", "1.0.0", mac, 0, 3) == SIGNED_OTA_DECISION_INSTALL);
    CHECK(signed_ota_decide(&m, "demo-device", "1.0.0", mac, 2, 3) == SIGNED_OTA_DECISION_INSTALL);
    CHECK(signed_ota_decide(&m, "demo-device", "1.0.0", mac, 3, 3) == SIGNED_OTA_DECISION_GAVE_UP);
    CHECK(signed_ota_decide(&m, "demo-device", "1.2.3", mac, 0, 3) == SIGNED_OTA_DECISION_UP_TO_DATE);
    CHECK(signed_ota_decide(&m, "demo-device", "1.3.0", mac, 0, 3) == SIGNED_OTA_DECISION_UP_TO_DATE);
    CHECK(signed_ota_decide(&m, "demo-device", "dirty", mac, 0, 3) == SIGNED_OTA_DECISION_BAD_VERSION);
    CHECK(signed_ota_decide(&m, "other", "1.0.0", mac, 0, 3) == SIGNED_OTA_DECISION_WRONG_PRODUCT);
    m.rollout = 0;
    CHECK(signed_ota_decide(&m, "demo-device", "1.0.0", mac, 0, 3) == SIGNED_OTA_DECISION_NOT_IN_ROLLOUT);

    printf("%d checks, %d failed\n", s_checks, s_failed);
    return s_failed != 0;
}
