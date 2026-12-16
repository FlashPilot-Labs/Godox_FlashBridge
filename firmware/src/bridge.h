#pragma once

#include "model.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

void fb_usb_start(QueueHandle_t state);
esp_err_t fb_http_start(QueueHandle_t state);
