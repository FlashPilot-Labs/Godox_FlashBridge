#pragma once

#include "upgrade.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

g3_progress_t fb_progress(void);
bool fb_enqueue(const g3_request_t *request);
void fb_usb_start(QueueHandle_t state);
esp_err_t fb_http_start(QueueHandle_t state);
