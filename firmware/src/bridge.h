#pragma once

#include "upgrade.h"
#include "hotspot.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

const fb_ap_t *fb_ap_current(void);
const fb_ap_t *fb_ap_defaults(void);
esp_err_t fb_ap_store(const fb_ap_t *config);
esp_err_t fb_ap_apply(const fb_ap_t *config);
void fb_http_reset_wifi(void);
g3_progress_t fb_progress(void);
bool fb_enqueue(const g3_request_t *request);
void fb_usb_start(QueueHandle_t state);
esp_err_t fb_http_start(QueueHandle_t state);
