/* SPDX-License-Identifier: MIT */
/* Demo application: shows how product firmware plugs into signed_ota. */

#include <stdio.h>
#include <stdlib.h>
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "signed_ota.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "protocol_examples_common.h"

static const char *TAG = "app";

#if CONFIG_DEMO_TEST_CA
extern const char test_ca_pem[] asm("_binary_ca_pem_start");
#endif

static bool ready_to_install(void *ctx)
{
    /* Replace with a real check, for example that no motor is running. */
    const int64_t start = CONFIG_DEMO_BUSY_START_S * 1000000LL;
    const int64_t end = start + CONFIG_DEMO_BUSY_S * 1000000LL;
    const int64_t now = esp_timer_get_time();
    return now < start || now >= end;
}

/* Replace with real checks, for example that every sensor answers. */
static bool self_test(void *ctx)
{
#if CONFIG_DEMO_FAULT_SELFTEST
    return false;
#elif CONFIG_DEMO_FAULT_LEAK
    if (esp_timer_get_time() < 10 * 1000000LL) {
        return false; /* lets the network come up first */
    }
    /* Room for two network packets stays free. Without it the emulator's Ethernet
     * driver loops forever, and the watchdog would end the test before this check does. */
    void *packets = malloc(3200);
    for (size_t block = 4096; block >= 32; block /= 2) {
        while (esp_get_free_heap_size() > 2800 + block && malloc(block) != NULL) {
        }
    }
    free(packets);
    ESP_LOGE(TAG, "built-in fault: %u bytes of memory left", (unsigned)esp_get_free_heap_size());
    return true;
#else
    return true;
#endif
}

#if CONFIG_DEMO_FAULT_NVS_FULL
static void fill_nvs(void)
{
    static const uint8_t blob[1024];
    nvs_handle_t nvs;
    char key[24];
    ESP_ERROR_CHECK(nvs_open("filler", NVS_READWRITE, &nvs));
    for (size_t size = sizeof(blob); size > 0; size /= 4) {
        for (int i = 0;; i++) {
            snprintf(key, sizeof(key), "%u_%d", (unsigned)size, i);
            if (nvs_set_blob(nvs, key, blob, size) != ESP_OK) {
                break;
            }
        }
    }
    for (int i = 0;; i++) {
        snprintf(key, sizeof(key), "n%d", i);
        if (nvs_set_u8(nvs, key, 0) != ESP_OK) {
            break;
        }
    }
    nvs_close(nvs);
    ESP_LOGE(TAG, "built-in fault: settings storage filled");
}
#endif

/* Replace with whatever puts motors or heaters in a safe state. */
static void before_restart(void *ctx)
{
    ESP_LOGI(TAG, "outputs set to their safe state");
}

void app_main(void)
{
    signed_ota_boot_guard(); /* must stay the first line, see signed_ota.h */
    ESP_LOGI(TAG, "%s %s", esp_app_get_description()->project_name,
             esp_app_get_description()->version);

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
#if CONFIG_DEMO_FAULT_NVS_FULL
    fill_nvs();
#endif
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

#if CONFIG_DEMO_FAULT_CRASH
    ESP_LOGE(TAG, "built-in fault: crash");
    abort();
#elif CONFIG_DEMO_FAULT_HANG
    ESP_LOGE(TAG, "built-in fault: hang");
    for (;;) {
    }
#elif CONFIG_DEMO_FAULT_BLOCK
    ESP_LOGE(TAG, "built-in fault: block");
    vTaskDelay(portMAX_DELAY);
#endif

    const signed_ota_config_t ota = {
        .manifest_url = CONFIG_DEMO_MANIFEST_URL,
#if CONFIG_DEMO_TEST_CA
        .ca_cert_pem = test_ca_pem,
#endif
        .ready_to_install = ready_to_install,
        .self_test = self_test,
        .before_restart = before_restart,
    };
    ESP_ERROR_CHECK(signed_ota_start(&ota)); /* before the network, see signed_ota.h */
    ESP_ERROR_CHECK(example_connect());
    signed_ota_check_now(); /* the network is up, so do not wait for the next retry */
}
