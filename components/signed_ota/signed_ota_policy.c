/* SPDX-License-Identifier: Apache-2.0 */
#include "signed_ota_policy.h"

#include <string.h>
#include "cJSON.h"

static bool copy_string(const cJSON *root, const char *key, char *out, size_t size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsString(item) || item->valuestring[0] == '\0') {
        return false;
    }
    size_t len = strlen(item->valuestring);
    if (len >= size) {
        return false;
    }
    memcpy(out, item->valuestring, len + 1);
    return true;
}

bool signed_ota_manifest_parse(const char *json, size_t len, signed_ota_manifest_t *out)
{
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (root == NULL) {
        return false;
    }
    const cJSON *rollout = cJSON_GetObjectItemCaseSensitive(root, "rollout");
    bool ok = copy_string(root, "product", out->product, sizeof(out->product)) &&
              copy_string(root, "version", out->version, sizeof(out->version)) &&
              copy_string(root, "url", out->url, sizeof(out->url)) &&
              strncmp(out->url, "https://", 8) == 0 &&
              cJSON_IsNumber(rollout) &&
              rollout->valuedouble >= 0 && rollout->valuedouble <= 100;
    if (ok) {
        out->rollout = rollout->valueint;
    }
    cJSON_Delete(root);
    return ok;
}

static bool parse_version(const char *text, uint32_t part[3])
{
    for (int i = 0; i < 3; i++) {
        uint32_t value = 0;
        int digits = 0;
        while (*text >= '0' && *text <= '9') {
            if (++digits > 6) {
                return false;
            }
            value = value * 10 + (uint32_t)(*text++ - '0');
        }
        if (digits == 0 || *text != (i < 2 ? '.' : '\0')) {
            return false;
        }
        text++;
        part[i] = value;
    }
    return true;
}

bool signed_ota_version_is_newer(const char *candidate, const char *current, bool *newer)
{
    uint32_t a[3], b[3];
    *newer = false;
    if (!parse_version(candidate, a) || !parse_version(current, b)) {
        return false;
    }
    for (int i = 0; i < 3; i++) {
        if (a[i] != b[i]) {
            *newer = a[i] > b[i];
            break;
        }
    }
    return true;
}

unsigned signed_ota_rollout_bucket(const uint8_t mac[6], const char *version)
{
    /* FNV-1a. Including the version picks a different first group each release. */
    uint32_t hash = 2166136261u;
    for (int i = 0; i < 6; i++) {
        hash = (hash ^ mac[i]) * 16777619u;
    }
    for (; *version != '\0'; version++) {
        hash = (hash ^ (uint8_t)*version) * 16777619u;
    }
    hash ^= hash >> 16;
    return hash % 100u;
}

signed_ota_decision_t signed_ota_decide(const signed_ota_manifest_t *manifest, const char *product,
                            const char *running_version, const uint8_t mac[6],
                            unsigned attempts, unsigned max_attempts)
{
    bool newer;
    if (strcmp(manifest->product, product) != 0) {
        return SIGNED_OTA_DECISION_WRONG_PRODUCT;
    }
    if (!signed_ota_version_is_newer(manifest->version, running_version, &newer)) {
        return SIGNED_OTA_DECISION_BAD_VERSION;
    }
    if (!newer) {
        return SIGNED_OTA_DECISION_UP_TO_DATE;
    }
    if (attempts >= max_attempts) {
        return SIGNED_OTA_DECISION_GAVE_UP;
    }
    if (signed_ota_rollout_bucket(mac, manifest->version) >= (unsigned)manifest->rollout) {
        return SIGNED_OTA_DECISION_NOT_IN_ROLLOUT;
    }
    return SIGNED_OTA_DECISION_INSTALL;
}

const char *signed_ota_decision_name(signed_ota_decision_t decision)
{
    switch (decision) {
    case SIGNED_OTA_DECISION_INSTALL: return "install";
    case SIGNED_OTA_DECISION_UP_TO_DATE: return "up to date";
    case SIGNED_OTA_DECISION_WRONG_PRODUCT: return "manifest is for another product";
    case SIGNED_OTA_DECISION_NOT_IN_ROLLOUT: return "not in this rollout group yet";
    case SIGNED_OTA_DECISION_GAVE_UP: return "this version failed too often, ignoring it";
    case SIGNED_OTA_DECISION_BAD_VERSION: return "version is not MAJOR.MINOR.PATCH";
    }
    return "unknown";
}
