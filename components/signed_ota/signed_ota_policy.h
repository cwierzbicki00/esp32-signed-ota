/* SPDX-License-Identifier: Apache-2.0 */
/* Update decisions with no hardware or network access, so they run in host tests. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char product[32];
    char version[32];
    char url[256];
    int rollout; /* percent of devices, 0 to 100 */
} signed_ota_manifest_t;

typedef enum {
    SIGNED_OTA_DECISION_INSTALL,
    SIGNED_OTA_DECISION_UP_TO_DATE,
    SIGNED_OTA_DECISION_WRONG_PRODUCT,
    SIGNED_OTA_DECISION_NOT_IN_ROLLOUT,
    SIGNED_OTA_DECISION_GAVE_UP,
    SIGNED_OTA_DECISION_BAD_VERSION,
} signed_ota_decision_t;

/* False if a field is missing, too long, out of range, or not https. */
bool signed_ota_manifest_parse(const char *json, size_t len, signed_ota_manifest_t *out);

/* Strict "MAJOR.MINOR.PATCH". Sets *newer when candidate is above current. */
bool signed_ota_version_is_newer(const char *candidate, const char *current, bool *newer);

/* Stable 0..99 value per device and version. */
unsigned signed_ota_rollout_bucket(const uint8_t mac[6], const char *version);

signed_ota_decision_t signed_ota_decide(const signed_ota_manifest_t *manifest, const char *product,
                            const char *running_version, const uint8_t mac[6],
                            unsigned attempts, unsigned max_attempts);

const char *signed_ota_decision_name(signed_ota_decision_t decision);
