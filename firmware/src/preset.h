#pragma once
#include <stdbool.h>
#include <stdint.h>

#define FB_PRESET_COUNT 5u
// Wire and NVS v1: little-endian K, count, ordered IDs, UTF-8 name, zero padding.
typedef struct {
    uint8_t lo, hi, count, ids[100], name[32];
} fb_preset_t;
_Static_assert(sizeof(fb_preset_t) == 135, "preset layout");

bool fb_preset_valid(const fb_preset_t *preset);
