#include "upgrade.h"
#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void be32(uint8_t *p, uint32_t n)
{
    for (unsigned i = 0; i < 4; ++i) p[3 - i] = (uint8_t)(n >> (8 * i));
}

// Reject obvious wrong files without assuming a particular MCU, bootloader
// offset, application size or SRAM range. This is not a model check.
static bool plausible_image(const uint8_t *p, size_t n)
{
    if (n < G3_BLOCK || !memcmp(p, "PK\003\004", 4) ||
        !memcmp(p, "Rar!", 4) || !memcmp(p, "7z\xbc\xaf\x27\x1c", 6)) return false;
    // An ESP32-S3 app or merged board image belongs on the bridge only.
    if (p[0] == 0xe9 && p[1] && p[1] <= 16 && p[12] == 9 && !p[13]) return false;
    // Keep the Thumb bit check for recognizable ARM vectors. Other formats
    // need not share a Cortex-M vector table or any one Flash load address.
    uint32_t reset = le32(p + 4);
    if ((p[3] == 0x20 || p[3] == 0x10) && p[7] == 0x08 &&
        ((p[0] & 3) || !(reset & 1))) return false;
    return memcmp(p, p + 1, G3_PACKET - 1) != 0;
}

// The UI shows a bounded preview. G3 compares the ID with the full label,
// which may name several compatible products. Do not scan the firmware body.
static bool matches_label(const image_t *image, const uint8_t *data, const char *id)
{
    if (strcmp(image->footer, "md5") || image->size - image->body_size <= 26) return false;
    const uint8_t *label = data + image->body_size + 16;
    size_t n = image->size - image->body_size - 26;
    const uint8_t *end = memchr(label, 0, n);
    if (end) n = (size_t)(end - label);
    size_t len = strlen(id);
    for (size_t i = 0; i + len <= n; ++i)
        if (!memcmp(label + i, id, len)) return true;
    return false;
}

// An empty blocker only enables review. USB product strings are descriptive.
// G3 chooses its block protocol from the device's A1 reply, never the filename.
const char *g3_blocker(const device_t *d, const image_t *image, const uint8_t *data)
{
    if (!image->size || !data) return "file";
    if (!image->body_size || image->body_size > image->size || image->size > FB_CAPACITY ||
        !image->footer || (image->footer[0] ? strcmp(image->footer, "md5") != 0 :
                           image->body_size != image->size)) return "footer";
    if (!d->connections || d->vid != 0x0483 || d->pid != 0x572b || !d->hid.in || !d->hid.out)
        return "device";
    if (!strcmp(d->state, "identified") && d->identity[0] && d->reports) {
        if (!image->footer[0]) return "tag";
        if (!matches_label(image, data, d->identity)) return "model";
    } else if (strcmp(d->state, "no_reply") || d->attempts != 2 || d->reports || d->identity[0]) {
        return "device";
    }
    return plausible_image(data, image->body_size) ? "" : "format";
}

g3_progress_t g3_queued(const g3_request_t *req)
{
    g3_progress_t p = { .connection = req->connection, .phase = "queued", .active = true,
                       .total = (req->image.body_size + G3_BLOCK - 1) / G3_BLOCK };
    memcpy(p.token, req->token, sizeof(p.token));
    return p;
}

static g3_result_t ack(const g3_io_t *io, unsigned timeout_ms)
{
    uint8_t reply[G3_PACKET];
    g3_result_t r = io->receive(reply, timeout_ms);
    if (r != G3_OK) return r;
    // G3 uses generic replies. Never count an identity query or answer.
    if (!g3_valid(reply, sizeof(reply)) || reply[2] == 0xa1 || reply[2] == 0xa0)
        return G3_BAD_REPLY;
    return G3_OK;
}

static g3_result_t transfer(const g3_request_t *req, const g3_io_t *io, g3_progress_t *p)
{
    uint8_t packet[G3_PACKET] = {0};
    p->phase = "handshake";
    io->publish(p);
    g3_result_t r = io->send(packet);
    if (r != G3_OK) return r;
    if ((r = io->settle(100)) != G3_OK) return r;
    g3_seal(packet, 0x00);
    if ((r = io->send(packet)) != G3_OK || (r = ack(io, 10000)) != G3_OK) return r;

    p->phase = "prepare";
    io->publish(p);
    g3_seal(packet, 0x02);
    if ((r = io->send(packet)) != G3_OK || (r = ack(io, 60000)) != G3_OK) return r;

    p->phase = "writing";
    io->publish(p);
    uint8_t block[G3_BLOCK];
    for (unsigned i = 0; i < p->total; ++i) {
        size_t offset = i * G3_BLOCK;
        size_t n = req->image.body_size - offset;
        if (n > G3_BLOCK) n = G3_BLOCK;
        memcpy(block, req->data + offset, n);
        memset(block + n, 0xff, G3_BLOCK - n);
        uint32_t sum = 0;
        for (unsigned k = 0; k < G3_BLOCK; ++k) sum += block[k];

        // G3 reuses the previous report buffer, including its unused tail.
        if (req->modern) {
            be32(packet + 3, i);
            be32(packet + 7, sum);
            g3_seal(packet, 0x08);
        } else {
            packet[3] = (uint8_t)i;
            be32(packet + 4, sum);
            g3_seal(packet, 0x04 | ((i >> 4) & 0xf0));
        }
        if ((r = io->send(packet)) != G3_OK) return r;
        for (unsigned k = 0; k < G3_BLOCK; k += G3_PACKET) {
            memcpy(packet, block + k, G3_PACKET);
            if ((r = io->send(packet)) != G3_OK) return r;
        }
        if ((r = ack(io, 10000)) != G3_OK) return r;
        ++p->confirmed;
        io->publish(p);
    }
    return G3_OK;
}

void g3_run(const g3_request_t *req, const device_t *dev, const g3_io_t *io)
{
    g3_progress_t p = g3_queued(req);
    if (req->connection != dev->connections || req->modern != !!dev->identity[0] ||
        g3_blocker(dev, &req->image, req->data)[0]) p.error = G3_CHANGED;
    else p.error = transfer(req, io, &p);
    if (p.error == G3_OK) p.phase = "done";
    p.active = false;
    io->publish(&p); // Releases HTTP ownership lock. Do not touch req->data again.
}
