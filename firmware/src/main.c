#include "bridge.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#ifndef FB_PASSWORD
#define FB_PASSWORD "BridgeS3"
#endif
_Static_assert(sizeof(FB_PASSWORD) >= 9 && sizeof(FB_PASSWORD) <= 64, "WPA2 password length");

static void start_ap(void)
{
    // RF calibration uses NVS even if AP settings are kept only in RAM.
    esp_err_t nvs = nvs_flash_init();
    if (nvs != ESP_OK) ESP_LOGW("bridge", "NVS unavailable: %s", esp_err_to_name(nvs));
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    ESP_ERROR_CHECK(ap ? ESP_OK : ESP_ERR_NO_MEM);
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable = false;
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    wifi_config_t config = {
        .ap = { .ssid = "FlashBridge", .password = FB_PASSWORD,
                .authmode = WIFI_AUTH_WPA2_PSK, .channel = 6, .max_connection = 1 }
    };
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
    ESP_ERROR_CHECK(esp_wifi_start());
}

void app_main(void)
{
    QueueHandle_t snapshots = xQueueCreate(1, sizeof(device_t));
    ESP_ERROR_CHECK(snapshots ? ESP_OK : ESP_ERR_NO_MEM);
    fb_usb_start(snapshots);
    start_ap();
    ESP_ERROR_CHECK(fb_http_start(snapshots));
    ESP_LOGI("bridge", "FlashBridge " FB_VERSION " | http://192.168.4.1");
}
