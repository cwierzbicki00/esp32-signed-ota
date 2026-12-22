/* SPDX-License-Identifier: Apache-2.0 */
#include "signed_ota.h"

#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_efuse.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "signed_ota_policy.h"
#include "nvs.h"

static const char *TAG = "signed_ota";

#define NVS_NAMESPACE "signed_ota"
#define NVS_KEY_VERSION "try_version"
#define NVS_KEY_COUNT "try_count"
#define MANIFEST_MAX_BYTES 1023
#define HTTP_TIMEOUT_MS 30000 /* longest silence from the server */
#define TASK_STACK_BYTES 8192
#define TASK_PRIORITY 3

static signed_ota_config_t s_config;
static TaskHandle_t s_task;
static esp_timer_handle_t s_guard;
static bool s_guard_called;
static char s_buffer[MANIFEST_MAX_BYTES + 1]; /* used by the update task only */

static bool ready_to_install(void)
{
    return s_config.ready_to_install == NULL || s_config.ready_to_install(s_config.ctx);
}

static void restart(void)
{
    if (s_config.before_restart != NULL) {
        s_config.before_restart(s_config.ctx);
    }
    esp_restart();
}

static esp_http_client_config_t http_config(const char *url)
{
    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .keep_alive_enable = true,
    };
    if (s_config.ca_cert_pem != NULL) {
        config.cert_pem = s_config.ca_cert_pem;
    } else {
        config.crt_bundle_attach = esp_crt_bundle_attach;
    }
    return config;
}

/* Sends the request and reads the response headers. Redirects are not followed. */
static esp_err_t open_url(esp_http_client_handle_t client)
{
    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        return err;
    }
    if (esp_http_client_fetch_headers(client) < 0) {
        return ESP_ERR_TIMEOUT;
    }
    int status = esp_http_client_get_status_code(client);
    if (status != 200) {
        ESP_LOGW(TAG, "server answered HTTP %d", status);
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

/* ---- Attempt counter: stops a device reinstalling a broken version forever ---- */

static unsigned load_attempts(const char *version)
{
    nvs_handle_t nvs;
    char saved[32] = "";
    size_t size = sizeof(saved);
    uint8_t count = 0;

    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return 0;
    }
    if (nvs_get_str(nvs, NVS_KEY_VERSION, saved, &size) != ESP_OK ||
        strcmp(saved, version) != 0 ||
        nvs_get_u8(nvs, NVS_KEY_COUNT, &count) != ESP_OK) {
        count = 0;
    }
    nvs_close(nvs);
    return count;
}

static esp_err_t save_attempt(const char *version, unsigned count)
{
    nvs_handle_t nvs;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs), TAG, "open NVS");
    esp_err_t err = nvs_set_u8(nvs, NVS_KEY_COUNT, (uint8_t)count);
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, NVS_KEY_VERSION, version);
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

/*
 * True if this version was started and rolled back. The bootloader keeps that record
 * outside NVS, so it stops a reinstall loop even when the counter cannot be saved.
 */
static bool failed_before(const char *version)
{
    const esp_partition_t *slot = esp_ota_get_last_invalid_partition();
    esp_app_desc_t image;
    return slot != NULL && esp_ota_get_partition_description(slot, &image) == ESP_OK &&
           strncmp(image.version, version, sizeof(image.version)) == 0;
}

/* ---- Manifest ---- */

static esp_err_t fetch_manifest(signed_ota_manifest_t *manifest)
{
    esp_http_client_config_t config = http_config(s_config.manifest_url);
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }

    int length = 0;
    esp_err_t err = open_url(client);
    if (err == ESP_OK) {
        /* The buffer holds one byte more than allowed, so an oversized manifest is noticed. */
        length = esp_http_client_read_response(client, s_buffer, sizeof(s_buffer));
    }
    esp_http_client_cleanup(client);

    if (err != ESP_OK) {
        return err;
    }
    if (length <= 0 || length > MANIFEST_MAX_BYTES ||
        !signed_ota_manifest_parse(s_buffer, length, manifest)) {
        ESP_LOGW(TAG, "manifest not usable (%d bytes)", length);
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

/* ---- First start after an update ---- */

static bool pending_verify(void)
{
    esp_ota_img_states_t state;
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

/*
 * Runs when a new image is still unconfirmed well after its self-test should have
 * ended, so something is stuck. Resets like a watchdog, without calling product
 * code or shutdown handlers, because either could be what is stuck.
 */
static void guard_expired(void *arg)
{
    ESP_EARLY_LOGE(TAG, "new firmware is stuck, resetting to roll back");
    abort();
}

void signed_ota_boot_guard(void)
{
    const esp_timer_create_args_t args = { .callback = guard_expired, .name = "ota_guard" };
    s_guard_called = true;
    if (!pending_verify()) {
        return;
    }
    ESP_ERROR_CHECK(esp_timer_create(&args, &s_guard));
    ESP_ERROR_CHECK(esp_timer_start_once(
        s_guard, (CONFIG_SIGNED_OTA_SELFTEST_TIMEOUT_S + CONFIG_SIGNED_OTA_GUARD_MARGIN_S) * 1000000ULL));
}

/*
 * The new image is kept only if the product's own check passes AND it can still
 * reach the update server. Without the second condition a release that breaks
 * networking would be accepted and could never be fixed remotely.
 */
static void confirm_or_roll_back(void)
{
    /* Counted from power-on, like the guard. */
    const int64_t deadline = CONFIG_SIGNED_OTA_SELFTEST_TIMEOUT_S * 1000000LL;
    ESP_LOGI(TAG, "new firmware, self-test started");

    do {
        signed_ota_manifest_t manifest;
        esp_err_t err = ESP_OK;
        if (s_config.self_test != NULL && !s_config.self_test(s_config.ctx)) {
            ESP_LOGW(TAG, "self-test: product check not passing yet");
        } else if ((err = fetch_manifest(&manifest)) != ESP_OK) {
            ESP_LOGW(TAG, "self-test: update server not reached yet: %s", esp_err_to_name(err));
        } else if ((err = esp_ota_mark_app_valid_cancel_rollback()) != ESP_OK) {
            ESP_LOGE(TAG, "could not confirm firmware: %s", esp_err_to_name(err));
        } else {
            esp_timer_stop(s_guard);
            ESP_LOGI(TAG, "self-test passed, firmware confirmed");
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(3000));
    } while (esp_timer_get_time() < deadline);

    ESP_LOGE(TAG, "self-test failed, rolling back");
    if (s_config.before_restart != NULL) {
        s_config.before_restart(s_config.ctx);
    }
    esp_ota_mark_app_invalid_rollback_and_reboot();
    /* Only reached if ESP-IDF could not verify the older image. That can be this
     * firmware's fault, for example when memory has run out, so let the bootloader
     * decide: it checks the older image again from a clean start. */
    esp_restart();
}

/*
 * A rolled-back image runs again only if the bootloader found nothing else that
 * starts. It is then all there is, so it becomes the current version. Without this
 * the next update would be installed without a trial.
 */
static void keep_if_only_image(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(running, &state) != ESP_OK ||
        (state != ESP_OTA_IMG_ABORTED && state != ESP_OTA_IMG_INVALID)) {
        return;
    }
    ESP_LOGE(TAG, "no earlier firmware to roll back to, keeping this one");
    /* Selected again first, because the boot record still names the other slot. */
    esp_err_t err = esp_ota_set_boot_partition(running);
    if (err == ESP_OK) {
        err = esp_ota_mark_app_valid_cancel_rollback();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "could not keep it: %s", esp_err_to_name(err));
    }
}

/* ---- Install ---- */

/*
 * Checks the header of the new image. These fields are covered by the image
 * signature, unlike the manifest, so an attacker who controls the server cannot
 * use an old signed release to downgrade a device.
 */
static esp_err_t check_image(const esp_app_desc_t *image, const signed_ota_manifest_t *manifest)
{
    const esp_app_desc_t *running = esp_app_get_description();
    bool newer;
    if (image->magic_word != ESP_APP_DESC_MAGIC_WORD) {
        ESP_LOGE(TAG, "not a firmware image");
        return ESP_ERR_INVALID_VERSION;
    }
    if (strncmp(image->project_name, running->project_name, sizeof(image->project_name)) != 0) {
        ESP_LOGE(TAG, "image is for another product");
        return ESP_ERR_INVALID_VERSION;
    }
    if (strncmp(image->version, manifest->version, sizeof(image->version)) != 0 ||
        !signed_ota_version_is_newer(image->version, running->version, &newer) || !newer) {
        ESP_LOGE(TAG, "image version does not match the manifest or is not newer");
        return ESP_ERR_INVALID_VERSION;
    }
    if (!esp_efuse_check_secure_version(image->secure_version)) {
        ESP_LOGE(TAG, "image security version is too old");
        return ESP_ERR_INVALID_VERSION;
    }
    return ESP_OK;
}

/*
 * Downloads into the unused slot. This does not use esp_https_ota: up to at least
 * ESP-IDF v5.5.7 that component waits forever when a server goes silent without
 * closing the connection. Here 30 silent seconds end the download.
 */
static esp_err_t download(const signed_ota_manifest_t *manifest, const esp_partition_t *slot)
{
    const size_t desc_offset = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
    const int64_t deadline = esp_timer_get_time() + CONFIG_SIGNED_OTA_DOWNLOAD_TIMEOUT_S * 1000000LL;
    esp_http_client_config_t config = http_config(manifest->url);
    esp_ota_handle_t ota = 0;
    esp_app_desc_t image;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = open_url(client);
    if (err != ESP_OK) {
        goto done;
    }

    int length = esp_http_client_read(client, s_buffer, sizeof(s_buffer));
    if (length < (int)(desc_offset + sizeof(image))) {
        ESP_LOGE(TAG, "image header not received");
        err = ESP_ERR_INVALID_SIZE;
        goto done;
    }
    memcpy(&image, s_buffer + desc_offset, sizeof(image));
    err = check_image(&image, manifest);
    if (err != ESP_OK) {
        goto done;
    }

    ESP_LOGI(TAG, "downloading %s", manifest->version);
    err = esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &ota);
    while (err == ESP_OK && length > 0) {
        err = esp_ota_write(ota, s_buffer, length);
        if (err == ESP_OK && esp_timer_get_time() > deadline) {
            err = ESP_ERR_TIMEOUT;
        }
        if (err == ESP_OK) {
            length = esp_http_client_read(client, s_buffer, sizeof(s_buffer));
        }
    }
    if (err == ESP_OK && !esp_http_client_is_complete_data_received(client)) {
        ESP_LOGE(TAG, "download stopped before the end");
        err = ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK) {
        err = esp_ota_end(ota); /* verifies chip type, hash and signature */
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "image rejected");
        }
    } else if (ota != 0) {
        esp_ota_abort(ota);
    }

done:
    esp_http_client_cleanup(client);
    return err;
}

static esp_err_t install(const signed_ota_manifest_t *manifest, unsigned attempts)
{
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    esp_err_t err = download(manifest, slot);
    /* A dropped connection is not the image's fault, so it is not counted. */
    if (err != ESP_OK && err != ESP_ERR_OTA_VALIDATE_FAILED) {
        return err;
    }
    /* Counted before the slot is selected: after that a power cut starts it. If
     * saving fails the update goes on, see failed_before(). */
    esp_err_t save_err = save_attempt(manifest->version, attempts + 1);
    if (save_err != ESP_OK) {
        ESP_LOGE(TAG, "could not save the attempt count: %s", esp_err_to_name(save_err));
    }
    if (err != ESP_OK) {
        return err;
    }
    ESP_RETURN_ON_ERROR(esp_ota_set_boot_partition(slot), TAG, "select new image");
    ESP_LOGI(TAG, "image verified");

    if (!ready_to_install()) {
        ESP_LOGI(TAG, "waiting for the device to be idle");
        do {
            vTaskDelay(pdMS_TO_TICKS(1000));
        } while (!ready_to_install());
    }
    ESP_LOGI(TAG, "restarting into %s", manifest->version);
    restart();
    return ESP_OK;
}

/* Returns the number of seconds to wait before the next check. */
static uint32_t check_once(void)
{
    const esp_app_desc_t *running = esp_app_get_description();
    signed_ota_manifest_t manifest;
    uint8_t mac[6];

    esp_err_t err = fetch_manifest(&manifest);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "check failed: %s", esp_err_to_name(err));
        return CONFIG_SIGNED_OTA_RETRY_S;
    }
    if (esp_read_mac(mac, ESP_MAC_BASE) != ESP_OK) {
        return CONFIG_SIGNED_OTA_RETRY_S;
    }

    unsigned attempts = load_attempts(manifest.version);
    if (attempts == 0 && failed_before(manifest.version)) {
        attempts = CONFIG_SIGNED_OTA_MAX_ATTEMPTS;
    }
    signed_ota_decision_t decision = signed_ota_decide(&manifest, running->project_name, running->version, mac,
                                           attempts, CONFIG_SIGNED_OTA_MAX_ATTEMPTS);
    ESP_LOGI(TAG, "running %s, offered %s: %s", running->version, manifest.version,
             signed_ota_decision_name(decision));
    if (decision != SIGNED_OTA_DECISION_INSTALL) {
        return CONFIG_SIGNED_OTA_CHECK_INTERVAL_S;
    }
    if (!ready_to_install()) {
        ESP_LOGI(TAG, "device is busy, update postponed");
        return CONFIG_SIGNED_OTA_RETRY_S;
    }

    err = install(&manifest, attempts); /* restarts on success */
    ESP_LOGE(TAG, "update failed: %s", esp_err_to_name(err));
    return CONFIG_SIGNED_OTA_RETRY_S;
}

static void ota_task(void *arg)
{
    if (pending_verify()) {
        confirm_or_roll_back();
    }
    keep_if_only_image();
    for (;;) {
        uint32_t wait_s = check_once();
        wait_s += esp_random() % (wait_s / 10 + 1);
        /* Not pdMS_TO_TICKS: that overflows 32 bits after about 12 hours. */
        ulTaskNotifyTake(pdTRUE, wait_s * configTICK_RATE_HZ);
    }
}

esp_err_t signed_ota_start(const signed_ota_config_t *config)
{
    if (s_task != NULL || !s_guard_called) {
        ESP_LOGE(TAG, "already started, or signed_ota_boot_guard() was not called");
        return ESP_ERR_INVALID_STATE;
    }
    if (config == NULL || config->manifest_url == NULL ||
        strncmp(config->manifest_url, "https://", 8) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    s_config = *config;
    if (xTaskCreate(ota_task, "signed_ota", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void signed_ota_check_now(void)
{
    if (s_task != NULL) {
        xTaskNotifyGive(s_task);
    }
}
