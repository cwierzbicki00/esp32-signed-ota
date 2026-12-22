/* SPDX-License-Identifier: MIT */
/* Signed A/B over-the-air updates with automatic rollback. */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    /* https:// address of the manifest. Must stay valid for the program's life. */
    const char *manifest_url;

    /* CA certificate (PEM) for the server. NULL uses the public CA bundle. */
    const char *ca_cert_pem;

    /* Return true when it is safe to write flash and restart, for example because no
     * motor is running. Asked before the download and again before the restart. NULL
     * means always safe. Not asked when a bad release is rolled back: that restart
     * cannot wait. */
    bool (*ready_to_install)(void *ctx);

    /* Return true when this product's own hardware works. Asked repeatedly after
     * an update until it passes or time runs out. NULL means nothing to check. */
    bool (*self_test)(void *ctx);

    /* Last call before a planned restart, to put outputs in a safe state. May be
     * NULL. Not called when a crashed or stuck release is reset. */
    void (*before_restart)(void *ctx);

    void *ctx;
} signed_ota_config_t;

/*
 * Call this as the first line of app_main(). After an update it starts a timer that
 * resets the device unless the new firmware is confirmed in time. That catches a
 * release that gets stuck before signed_ota_start(). It does nothing otherwise.
 */
void signed_ota_boot_guard(void);

/*
 * Starts the update task. Call it once, after nvs_flash_init() and
 * esp_netif_init(), but BEFORE waiting for Wi-Fi. After an update this task is
 * what rolls the device back if the new firmware cannot get online, so it has to
 * be running while the connection is still being made.
 *
 * Returns ESP_ERR_INVALID_STATE if signed_ota_boot_guard() was not called first.
 */
esp_err_t signed_ota_start(const signed_ota_config_t *config);

/*
 * Checks for an update now instead of at the next interval. Call it each time the
 * network connects: the first check runs before the network is up, and would
 * otherwise be repeated only after CONFIG_SIGNED_OTA_RETRY_S.
 */
void signed_ota_check_now(void);
