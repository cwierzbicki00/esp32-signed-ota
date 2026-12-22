idf_component_register(
    SRCS "signed_ota.c" "signed_ota_policy.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES app_update efuse esp_app_format esp_http_client
                  esp_hw_support esp_partition esp_timer json mbedtls nvs_flash)
