#include "hotspot.h"
#include <string.h>

// A Wi-Fi name is limited by encoded bytes. Reject embedded controls, overlong
// encoding, surrogate code points and incomplete UTF-8 sequences.
static bool valid_name(const uint8_t *name, size_t size)
{
    if (!size || size > FB_SSID_MAX || name[0] == ' ' || name[size-1] == ' ') return false;
    for (size_t i = 0; i < size; ) {
        unsigned c = name[i++];
        if (c < 32 || c == 127) return false;
        if (c < 128) continue;
        if (c < 0xc2 || c > 0xf4) return false;
        unsigned n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (n > size - i) return false;
        if ((c == 0xe0 && name[i] < 0xa0) || (c == 0xed && name[i] >= 0xa0) ||
            (c == 0xf0 && name[i] < 0x90) || (c == 0xf4 && name[i] >= 0x90)) return false;
        while (n--) if ((name[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}

bool fb_ap_valid(const fb_ap_t *config)
{
    const char *name_end = memchr(config->name, 0, sizeof(config->name));
    const char *end = memchr(config->password, 0, sizeof(config->password));
    if (!name_end || !end || end - config->password < 8 ||
        !valid_name((const uint8_t *)config->name, name_end - config->name)) return false;
    for (const char *p = config->password; p < end; ++p)
        if ((unsigned char)*p < 32 || (unsigned char)*p > 126) return false;
    return true;
}

// One newline separates the UTF-8 SSID and optional new WPA2 passphrase.
bool fb_ap_parse(fb_ap_t *next, const fb_ap_t *current, const uint8_t *body, size_t len)
{
    if (!len || len > FB_WIFI_MAX || memchr(body, 0, len)) return false;
    const uint8_t *sep = memchr(body, '\n', len);
    if (!sep) return false;
    size_t name_len = sep - body, pass_len = len - name_len - 1;
    if (name_len > FB_SSID_MAX || pass_len > FB_PASS_MAX) return false;
    fb_ap_t candidate = {0};
    memcpy(candidate.name, body, name_len);
    if (pass_len) memcpy(candidate.password, sep + 1, pass_len);
    else memcpy(candidate.password, current->password, sizeof(candidate.password));
    if (!fb_ap_valid(&candidate)) return false;
    *next = candidate;
    return true;
}

void fb_ap_json_name(const fb_ap_t *config, char out[FB_SSID_MAX * 2 + 1])
{
    for (const char *p = config->name; *p; ++p) {
        if (*p == '"' || *p == '\\') *out++ = '\\';
        *out++ = *p;
    }
    *out = 0;
}
