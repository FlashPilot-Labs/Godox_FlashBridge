#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FB_SSID_MAX 32
#define FB_PASS_MAX 63
#define FB_WIFI_MAX (FB_SSID_MAX + 1 + FB_PASS_MAX)

typedef struct {
    char name[FB_SSID_MAX + 1];
    char password[FB_PASS_MAX + 1];
} fb_ap_t;

bool fb_valid_name(const uint8_t *name, size_t size);
bool fb_ap_valid(const fb_ap_t *config);
bool fb_ap_parse(fb_ap_t *next, const fb_ap_t *current, const uint8_t *body, size_t len);
void fb_ap_json_name(const fb_ap_t *config, char escaped[FB_SSID_MAX * 2 + 1]);
