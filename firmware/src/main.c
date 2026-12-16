#include "bridge.h"
#include <string.h>
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#ifndef FB_PASSWORD
#define FB_PASSWORD "BridgeS3"
#endif
_Static_assert(sizeof(FB_PASSWORD) >= 9 && sizeof(FB_PASSWORD) <= 64, "WPA2 password length");
static const fb_ap_t defaults = { .name = "FlashBridge", .password = FB_PASSWORD };
static fb_ap_t active;

const fb_ap_t *fb_ap_current(void) { return &active; }
const fb_ap_t *fb_ap_defaults(void) { return &defaults; }

// One versioned blob keeps both fields together across power loss. Never erase
// unrelated NVS entries, including the radio calibration data.
esp_err_t fb_ap_store(const fb_ap_t *config)
{
    if (!fb_ap_valid(config)) return ESP_ERR_INVALID_ARG;
    nvs_handle_t handle;
    esp_err_t err = nvs_open("flashbridge", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(handle, "ap_v1", config, sizeof(*config));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

static esp_err_t configure(const fb_ap_t *ap)
{
    wifi_config_t cfg = {
        .ap = { .authmode = WIFI_AUTH_WPA2_PSK, .channel = 6, .max_connection = 1 }
    };
    cfg.ap.ssid_len = (uint8_t)strlen(ap->name);
    memcpy(cfg.ap.ssid, ap->name, cfg.ap.ssid_len);
    memcpy(cfg.ap.password, ap->password, strlen(ap->password));
    return esp_wifi_set_config(WIFI_IF_AP, &cfg);
}

// Called only by the serial HTTP task, after it has sent the reply.
esp_err_t fb_ap_apply(const fb_ap_t *config)
{
    esp_err_t err = configure(config);
    if (err != ESP_OK) {
        esp_err_t rollback = fb_ap_store(&active);
        ESP_LOGE("bridge", "AP configuration failed (%s), rollback %s",
                 esp_err_to_name(err), esp_err_to_name(rollback));
        return err;
    }
    active = *config;
    esp_wifi_deauth_sta(0);
    return ESP_OK;
}

static void start_ap(void)
{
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
    active = defaults;
    nvs_handle_t handle;
    if (nvs == ESP_OK && nvs_open("flashbridge", NVS_READONLY, &handle) == ESP_OK) {
        fb_ap_t saved;
        size_t n = sizeof(saved);
        if (nvs_get_blob(handle, "ap_v1", &saved, &n) == ESP_OK &&
            n == sizeof(saved) && fb_ap_valid(&saved)) active = saved;
        nvs_close(handle);
    }
    if (configure(&active) != ESP_OK) {
        active = defaults;
        ESP_ERROR_CHECK(configure(&active));
    }
    ESP_ERROR_CHECK(esp_wifi_start());
}

static void watch_boot_button(void)
{
    gpio_config_t pin = { .pin_bit_mask = 1ULL << GPIO_NUM_0, .mode = GPIO_MODE_INPUT,
                          .pull_up_en = GPIO_PULLUP_ENABLE };
    if (gpio_config(&pin) != ESP_OK) return;
    // Require a fresh press after startup or an active transfer.
    bool armed = false, pressed = false;
    TickType_t started = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (fb_progress().active) {
            armed = pressed = false;
        } else if (gpio_get_level(GPIO_NUM_0)) {
            armed = true;
            pressed = false;
        } else if (armed && !pressed) {
            started = xTaskGetTickCount();
            pressed = true;
        } else if (armed && xTaskGetTickCount() - started >= pdMS_TO_TICKS(5000)) {
            armed = pressed = false;
            fb_http_reset_wifi();
        }
    }
}

void app_main(void)
{
    QueueHandle_t snapshots = xQueueCreate(1, sizeof(device_t));
    ESP_ERROR_CHECK(snapshots ? ESP_OK : ESP_ERR_NO_MEM);
    fb_usb_start(snapshots);
    start_ap();
    ESP_ERROR_CHECK(fb_http_start(snapshots));
    ESP_LOGI("bridge", "FlashBridge " FB_VERSION " | http://192.168.4.1");
    watch_boot_button();
}
