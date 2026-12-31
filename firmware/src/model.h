#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FB_VERSION "0.6"
#define FB_NAME_MAX 180
#define FB_CAPACITY (4u * 1024 * 1024)
#define G3_PACKET 64
#define G3_MODEL 32
#define G3_LABEL 96

typedef struct {
    uint8_t number, in, out;
} hid_pair_t;

typedef struct {
    const char *state;   // Static strings only. These snapshots cross the core boundary.
    uint16_t vid, pid, revision;
    hid_pair_t hid;
    char product[49], identity[G3_MODEL + 1];
    unsigned connections, attempts, reports;
} device_t;

typedef struct {
    size_t size, body_size;
    char sha256[65];
    char filename[FB_NAME_MAX + 1]; // URI-encoded display name only
    const char *footer;
    char label[G3_LABEL + 1];
} image_t;

bool g3_find_interface(const uint8_t *config, size_t bytes, hid_pair_t *pair);
void g3_seal(uint8_t packet[G3_PACKET], uint8_t command);
bool g3_valid(const uint8_t *packet, size_t length);
void g3_query(uint8_t packet[G3_PACKET]);
bool g3_identity(const uint8_t *packet, size_t length, char identity[G3_MODEL + 1]);
typedef bool (*md5_check_t)(const uint8_t *data, size_t len, const uint8_t *reference);
void fb_check_footer(image_t *info, const uint8_t *data, md5_check_t verify);
bool fb_valid_sha256(const char *value);
bool fb_accept_image(image_t *info, size_t size, const uint8_t digest[32], const char *expected);
void fb_printable(char *dst, size_t capacity, const uint8_t *src, size_t len, size_t stride);
