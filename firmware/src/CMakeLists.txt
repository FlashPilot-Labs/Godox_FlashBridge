idf_component_register(SRCS "main.c" "hotspot.c" "preset.c" "usb.c" "model.c" "upgrade.c" "http.c" "slots.c" "storage.c"
    PRIV_REQUIRES esp_partition esp_driver_gpio esp_wifi esp_event esp_netif esp_http_server esp_timer nvs_flash mbedtls
    EMBED_TXTFILES "../../web/index.html" "../../web/hash.js" "../../web/sync/ui.js"
                   "../../web/sync/analysis.js" "../../web/sync/firmware.js"
                   "../../web/sync/devices.json" "../../web/sync/worker.js")
