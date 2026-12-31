#include "model.h"
#include <string.h>

// Select a unique non-boot HID in the active configuration. A composite
// device may also have unrelated interfaces. Never mix their endpoints.
bool g3_find_interface(const uint8_t *config, size_t bytes, hid_pair_t *pair)
{
    if (!config || !pair || bytes < 9 || config[0] < 9 || config[1] != 2 ||
        (size_t)(config[2] | (config[3] << 8)) != bytes || !config[4]) return false;
    hid_pair_t candidate = {0}, found = {0};
    unsigned interfaces = 0, endpoints = 0, declared = 0;
    bool hid = false, have_interface = false;
    for (size_t pos = config[0]; ; ) {
        const uint8_t *d = config + pos;
        if (pos < bytes && (bytes - pos < 2 || d[0] < 2 || d[0] > bytes - pos)) return false;
        if (pos == bytes || d[1] == 4) {
            if (endpoints != declared) return false;
            if (hid && candidate.in && candidate.out) {
                if (found.in) return false;
                found = candidate;
            }
            if (pos == bytes) break;
            if (d[0] < 9) return false;
            have_interface = true;
            if (!d[3]) ++interfaces;
            endpoints = 0;
            declared = d[4];
            hid = !d[3] && declared == 2 && d[5] == 3 && !d[6] && !d[7];
            candidate = (hid_pair_t){ .number = d[2] };
        } else if (d[1] == 5) {
            if (!have_interface || d[0] < 7 || ++endpoints > declared) return false;
            if (hid) {
                if (!(d[2] & 15) || (d[2] & 0x70) || (d[3] & 3) != 3 ||
                    d[4] != G3_PACKET || d[5] || !d[6]) hid = false;
                else if (d[2] & 0x80) candidate.in = d[2];
                else candidate.out = d[2];
            }
        }
        pos += d[0];
    }
    if (interfaces != config[4] || !found.in) return false;
    *pair = found;
    return true;
}

// ASCII safe for JSON. Replace unsupported characters, never use device data as HTML.
void fb_printable(char *dst, size_t capacity, const uint8_t *src, size_t len, size_t stride)
{
    size_t n = 0;
    for (size_t i = 0; i < len && n + 1 < capacity; i++) {
        unsigned c = src[i * stride];
        if (stride == 2) c |= (unsigned)src[i * stride + 1] << 8;
        if (!c) break;
        dst[n++] = c >= 32 && c <= 126 && c != '"' && c != '\\' ? (char)c : '?';
    }
    while (n && dst[n - 1] == ' ') n--;
    dst[n] = 0;
}

static uint32_t report_sum(const uint8_t *p)
{
    uint32_t sum = 0;
    for (unsigned i = 0; i < 60; i++) sum += p[i];
    return sum;
}

void g3_query(uint8_t packet[G3_PACKET])
{
    // Windows HIDAPI prepends a zero report-ID placeholder. It is not payload.
    memset(packet, 0, G3_PACKET);
    g3_seal(packet, 0xa0);
}

void g3_seal(uint8_t packet[G3_PACKET], uint8_t command)
{
    packet[0] = 0xaa;
    packet[1] = 0x55;
    packet[2] = command;
    uint32_t sum = report_sum(packet);
    for (unsigned i = 0; i < 4; i++) packet[63 - i] = (uint8_t)(sum >> (8 * i));
}

bool g3_valid(const uint8_t *p, size_t length)
{
    if (length != G3_PACKET || p[0] != 0xaa || p[1] != 0x55) return false;
    uint32_t sum = report_sum(p);
    for (unsigned i = 0; i < 4; i++) {
        if (p[63 - i] != (uint8_t)(sum >> (8 * i))) return false;
    }
    return true;
}

bool g3_identity(const uint8_t *p, size_t length, char identity[G3_MODEL + 1])
{
    identity[0] = 0;
    if (!g3_valid(p, length) || p[2] != 0xa1) return false;
    for (unsigned i = 3; i < 3 + G3_MODEL && p[i]; i++) {
        if (p[i] < 32 || p[i] > 126 || p[i] == '"' || p[i] == '\\') return false;
    }
    fb_printable(identity, G3_MODEL + 1, p + 3, G3_MODEL, 1);
    return identity[0] != 0;
}

// Optional G3 suffix: body | 16-byte MD5 | model text | LE16 length | marker.
// Only the body is covered. Never treat the label as proof of the device model.
void fb_check_footer(image_t *info, const uint8_t *data, md5_check_t verify)
{
    const uint8_t marker[] = {0xaa,0x55,0x66,0x99,0x77,0x88,0x22,0x33};
    const size_t n = info->size;
    info->body_size = n;
    info->footer = "";
    info->label[0] = 0;
    if (n < 8 || memcmp(data + n - 8, marker, 8)) return;
    info->body_size = 0;
    info->footer = "invalid";
    if (n <= 26) return;
    const size_t len = data[n - 10] | ((size_t)data[n - 9] << 8);
    if (len >= n - 26 || len == 0) return;
    size_t body = n - len - 26;
    if (!verify(data, body, data + body)) return;
    info->body_size = body;
    info->footer = "md5";
    fb_printable(info->label, sizeof(info->label), data + body + 16, len, 1);
}

bool fb_valid_sha256(const char *value)
{
    return value && strlen(value) == 64 && strspn(value, "0123456789abcdef") == 64;
}

bool fb_accept_image(image_t *info, size_t size, const uint8_t digest[32], const char *expected)
{
    // A digest describes this upload only. No device or version lookup.
    static const char hex[] = "0123456789abcdef";
    *info = (image_t){0};
    if (!size || size > FB_CAPACITY || !fb_valid_sha256(expected)) return false;
    for (size_t i = 0; i < 32; i++) {
        if (expected[2*i] != hex[digest[i] >> 4] ||
            expected[2*i + 1] != hex[digest[i] & 15]) return false;
    }
    memcpy(info->sha256, expected, 65);
    info->size = size;
    return true;
}
