set(embed)
if(CONFIG_DEMO_TEST_CA)
    set(embed "$ENV{TEST_CA}")
endif()
idf_component_register(
    SRCS "app_main.c"
    EMBED_TXTFILES ${embed}
    PRIV_REQUIRES esp_app_format esp_event esp_netif esp_timer signed_ota nvs_flash
                  protocol_examples_common)
