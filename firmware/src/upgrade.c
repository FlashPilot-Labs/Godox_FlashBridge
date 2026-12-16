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

// Legacy Godox_IAP gives no model. Restrict this manual path to the tested
// X3-S app layout. These checks cannot establish provenance or exact model.
static bool x3_layout(const uint8_t *p, size_t n)
{
    const uint32_t base = 0x08004800;
    if (n < 1024 || n > 0x08100000 - base) return false;
    uint32_t sp = le32(p);
    if ((sp & 3) || sp <= 0x20000000 || sp > 0x20080000) return false;
    for (unsigned i = 1; i < 16; ++i) {
        uint32_t handler = le32(p + 4 * i);
        if (!handler && i > 3) continue;
        if (!(handler & 1) || handler < base + 64 || handler >= base + n) return false;
    }
    return true;
}

// Empty string means eligible for manual confirmation, never automatic start.
const char *g3_blocker(const device_t *d, const image_t *image, const uint8_t *data)
{
    if (!image->size || !data) return "file";
    if (!image->body_size || image->body_size > image->size || image->size > FB_CAPACITY ||
        !image->footer || !strcmp(image->footer,"invalid")) return "footer";
    if (!d->connections || d->vid != 0x0483 || d->pid != 0x572b || !d->hid.in || !d->hid.out)
        return "device";
    if (!strcmp(d->state, "identified") && d->identity[0]) {
        if (strcmp(image->footer, "md5") || !strstr(image->label, d->identity)) return "model";
        if (image->body_size < G3_BLOCK) return "format";
        if (!strcmp(d->identity, "X3S") || !strcmp(d->identity, "X3-S"))
            return x3_layout(data, image->body_size) ? "" : "format";
        return "";
    }
    if (strcmp(d->state, "no_reply") || strcmp(d->product, "Godox_IAP") ||
        d->attempts != 2 || d->reports || d->identity[0]) return "device";
    if (image->footer[0] && !strstr(image->label,"X3S") && !strstr(image->label,"X3-S"))
        return "model";
    return x3_layout(data, image->body_size) ? "" : "format";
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
