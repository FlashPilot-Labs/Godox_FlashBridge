#pragma once
#include "model.h"

#define G3_BLOCK 1024u
typedef enum { G3_OK, G3_TIMEOUT, G3_IO, G3_REMOVED, G3_BAD_REPLY, G3_CHANGED } g3_result_t;

typedef struct {
    unsigned connection;
    char token[17];
    const uint8_t *data;
    image_t image;
    bool modern;
} g3_request_t;

typedef struct {
    unsigned connection, confirmed, total;
    char token[17];
    const char *phase;
    g3_result_t error;
    bool active;
} g3_progress_t;

typedef struct {
    g3_result_t (*send)(const uint8_t *packet);
    g3_result_t (*settle)(unsigned ms);
    g3_result_t (*receive)(uint8_t *packet, unsigned timeout_ms);
    void (*publish)(const g3_progress_t *status);
} g3_io_t;

const char *g3_blocker(const device_t *d, const image_t *image, const uint8_t *data);
g3_progress_t g3_queued(const g3_request_t *request);
void g3_run(const g3_request_t *request, const device_t *device, const g3_io_t *io);
