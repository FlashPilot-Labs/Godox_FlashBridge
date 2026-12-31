#include "bridge.h"
#include <string.h>
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "usb/usb_host.h"

static const char *TAG = "usb";
static QueueHandle_t snapshots, requests, progress;
static usb_host_client_handle_t client;
static device_t dev;

typedef struct {
    usb_device_handle_t handle;
    usb_transfer_t *rx, *tx;
    bool reading, writing, claimed, gone, probing, stopping;
    bool ready, running, received, used;
    int64_t deadline;
} link_t;
static link_t link_state;
static uint8_t pending_addr;

static void publish(const char *state)
{
    dev.state = state;
    xQueueOverwrite(snapshots, &dev);
    ESP_LOGI(TAG, "%s %04x:%04x", state, dev.vid, dev.pid);
}

static void event_cb(const usb_host_client_event_msg_t *msg, void *arg)
{
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV)
        pending_addr = msg->new_dev.address;
    else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE &&
             msg->dev_gone.dev_hdl == link_state.handle)
        link_state.gone = true;
}

static bool complete(usb_transfer_t *t)
{
    return t->status == USB_TRANSFER_STATUS_COMPLETED && t->actual_num_bytes == G3_PACKET;
}

static void done(usb_transfer_t *t)
{
    link_t *l = &link_state;
    if (t == l->rx) l->reading = false;
    else l->writing = false;
    if (l->gone || l->stopping) return;
    if (l->running) {
        if (t == l->rx) l->received = true;
        return;
    }
    if (!l->probing && !l->ready) return;
    if (!complete(t)) {
        l->probing = l->ready = false;
        publish("io_error");
        return;
    }
    if (t == l->rx) {
        char id[G3_MODEL + 1];
        ++dev.reports;
        if (!g3_identity(t->data_buffer, G3_PACKET, id) ||
            (dev.identity[0] && strcmp(dev.identity, id))) {
            l->probing = l->ready = false;
            dev.identity[0] = 0;
            publish("invalid_reply");
            return;
        }
        strcpy(dev.identity, id);
        // A late A1 cancels manual review. A duplicate must match the first.
        if (l->ready) publish("identified");
    }
}

static bool submit(usb_transfer_t *t, uint8_t ep)
{
    t->device_handle = link_state.handle;
    t->bEndpointAddress = ep;
    t->num_bytes = G3_PACKET;
    t->callback = done;
    return usb_host_transfer_submit(t) == ESP_OK;
}

static void service_probe(void)
{
    link_t *l = &link_state;
    // G3 issues two consecutive A0 writes, even when the first returns A1.
    // Leave an IN pending for a possible duplicate, or the first handshake.
    if (!l->reading && dev.reports < 2) {
        l->reading = submit(l->rx, dev.hid.in);
        if (!l->reading) {
            l->probing = false;
            publish("io_error");
            return;
        }
    }
    bool sent = dev.attempts == 2 && !l->writing;
    if ((sent && dev.identity[0]) || esp_timer_get_time() >= l->deadline) {
        l->probing = false;
        l->ready = sent && (dev.identity[0] || (!dev.reports && l->reading));
        publish(!l->ready ? "io_error" : dev.identity[0] ? "identified" : "no_reply");
        return;
    }
    if (!l->writing && dev.attempts < 2) {
        g3_query(l->tx->data_buffer);
        l->writing = submit(l->tx, dev.hid.out);
        if (!l->writing) {
            l->probing = false;
            publish("io_error");
            return;
        }
        ++dev.attempts;
        publish("query");
    }
}

static void inspect(uint8_t addr)
{
    link_t *l = &link_state;
    dev = (device_t){ .connections = dev.connections };
    if (usb_host_device_open(client, addr, &l->handle) != ESP_OK) {
        publish("open_error");
        return;
    }
    dev.connections++;
    const usb_device_desc_t *desc;
    const usb_config_desc_t *config;
    usb_device_info_t info;
    if (usb_host_get_device_descriptor(l->handle, &desc) != ESP_OK ||
        usb_host_device_info(l->handle, &info) != ESP_OK) {
        publish("open_error");
        return;
    }
    dev.vid = desc->idVendor;
    dev.pid = desc->idProduct;
    dev.revision = desc->bcdDevice;
    const usb_str_desc_t *product = info.str_desc_product;
    if (product && product->bLength >= 2)
        fb_printable(dev.product, sizeof(dev.product), (const uint8_t *)product + 2,
                     (product->bLength - 2) / 2, 2);
    if (dev.vid != 0x0483 || dev.pid != 0x572b) {
        publish("other");
        return;
    }
    if (usb_host_get_active_config_descriptor(l->handle, &config) != ESP_OK ||
        !g3_find_interface((const uint8_t *)config, config->wTotalLength, &dev.hid)) {
        publish("layout");
        return;
    }
    if (usb_host_interface_claim(client, l->handle, dev.hid.number, 0) != ESP_OK) {
        publish("io_error");
        return;
    }
    l->claimed = true;
    if (usb_host_transfer_alloc(G3_PACKET, 0, &l->rx) != ESP_OK ||
        usb_host_transfer_alloc(G3_PACKET, 0, &l->tx) != ESP_OK) {
        publish("io_error");
        return;
    }
    l->probing = true;
    l->deadline = esp_timer_get_time() + 2000000;
}

static void cancel(uint8_t ep)
{
    usb_host_endpoint_halt(link_state.handle, ep);
    usb_host_endpoint_flush(link_state.handle, ep);
}

// Callbacks run in our own event loop. Never release an interface or transfer
// until all completions (including unplug/cancel) have been delivered.
static void release_link(void)
{
    link_t *l = &link_state;
    if (!l->stopping) {
        l->stopping = true;
        if (l->reading) cancel(dev.hid.in);
        if (l->writing) cancel(dev.hid.out);
    }
    if (l->reading || l->writing) return;
    if (l->rx) { usb_host_transfer_free(l->rx); l->rx = NULL; }
    if (l->tx) { usb_host_transfer_free(l->tx); l->tx = NULL; }
    if (l->claimed) {
        if (usb_host_interface_release(client, l->handle, dev.hid.number) != ESP_OK) return;
        l->claimed = false;
    }
    if (l->gone) {
        if (usb_host_device_close(client, l->handle) != ESP_OK) return;
        *l = (link_t){0};
        dev = (device_t){ .connections = dev.connections };
        publish("waiting");
    }
}

g3_progress_t fb_progress(void)
{
    g3_progress_t p = { .phase = "idle" };
    xQueuePeek(progress, &p, 0);
    return p;
}

static void update(const g3_progress_t *p)
{
    xQueueOverwrite(progress, p);
}

// HTTP is the sole producer. Publish the lock before handing off the PSRAM pointer.
bool fb_enqueue(const g3_request_t *req)
{
    g3_progress_t previous = fb_progress();
    if (previous.active || previous.connection == req->connection) return false;
    g3_progress_t next = g3_queued(req);
    update(&next);
    if (xQueueSend(requests, req, 0) == pdTRUE) return true;
    update(&previous);
    return false;
}

static g3_result_t pump(void)
{
    esp_err_t e = usb_host_client_handle_events(client, pdMS_TO_TICKS(20));
    if (link_state.gone) return G3_REMOVED;
    return e == ESP_OK || e == ESP_ERR_TIMEOUT ? G3_OK : G3_IO;
}

static g3_result_t settle(unsigned ms)
{
    int64_t deadline = esp_timer_get_time() + (int64_t)ms * 1000;
    do {
        g3_result_t r = pump();
        if (r != G3_OK) return r;
        if (link_state.received) return G3_BAD_REPLY;
    } while (esp_timer_get_time() < deadline);
    return G3_OK;
}

static g3_result_t send_report(const uint8_t *packet)
{
    link_t *l = &link_state;
    if (l->gone) return G3_REMOVED;
    if (l->received || l->writing) return G3_BAD_REPLY;
    memcpy(l->tx->data_buffer, packet, G3_PACKET);
    l->writing = submit(l->tx, dev.hid.out);
    if (!l->writing) return G3_IO;
    int64_t deadline = esp_timer_get_time() + 5000000;
    while (l->writing) {
        g3_result_t r = pump();
        if (r != G3_OK) return r;
        if (l->writing && esp_timer_get_time() >= deadline) return G3_TIMEOUT;
    }
    return complete(l->tx) ? G3_OK : G3_IO;
}

static g3_result_t receive_report(uint8_t *packet, unsigned timeout_ms)
{
    link_t *l = &link_state;
    // Reuse any outstanding probe IN for the handshake.
    if (!l->received && !l->reading) {
        l->reading = submit(l->rx, dev.hid.in);
        if (!l->reading) return G3_IO;
    }
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (!l->received) {
        g3_result_t r = pump();
        if (!l->received && r != G3_OK) return r;
        if (!l->received && esp_timer_get_time() >= deadline) return G3_TIMEOUT;
    }
    l->received = false;
    if (!complete(l->rx)) return l->gone ? G3_REMOVED : G3_IO;
    memcpy(packet, l->rx->data_buffer, G3_PACKET);
    return G3_OK;
}

static void process_request(void)
{
    static const g3_io_t io = { send_report, settle, receive_report, update };
    g3_request_t req;
    if (xQueueReceive(requests, &req, 0) != pdTRUE) return;
    link_t *l = &link_state;
    if (req.connection != dev.connections || !l->ready || l->gone || l->used ||
        l->stopping || l->writing || req.modern != !!dev.identity[0]) {
        g3_progress_t p = g3_queued(&req);
        p.active = false;
        p.error = G3_CHANGED;
        update(&p);
        return;
    }
    l->running = l->used = true;
    g3_run(&req, &dev, &io);
    l->running = l->ready = false;
    g3_progress_t p = fb_progress();
    ESP_LOGI(TAG, "G3 %s: %u/%u, result %d", p.phase, p.confirmed, p.total, p.error);
}

static void usb_client(void *arg)
{
    link_t *l = &link_state;
    while (true) {
        if (pending_addr && !l->handle) {
            uint8_t addr = pending_addr;
            pending_addr = 0;
            inspect(addr);
        }
        if (l->gone) l->probing = l->ready = false;
        if (l->probing) service_probe();
        process_request();
        if (l->handle && !l->probing && !l->ready) release_link();
        // Consume a stale start even if a disconnect raced with the HTTP request.
        esp_err_t err = usb_host_client_handle_events(client, pdMS_TO_TICKS(20));
        if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
            ESP_LOGE(TAG, "USB events: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}

static void usb_daemon(void *arg)
{
    const usb_host_config_t config = { .intr_flags = ESP_INTR_FLAG_LOWMED };
    const usb_host_client_config_t cfg = {
        .max_num_event_msg = 8, .async = { .client_event_callback = event_cb },
    };
    esp_err_t err = usb_host_install(&config);
    if (err == ESP_OK) {
        err = usb_host_client_register(&cfg, &client);
        if (err != ESP_OK) usb_host_uninstall();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s", esp_err_to_name(err));
        publish("host_error");
        vTaskDelete(NULL);
        return;
    }
    publish("waiting");
    if (xTaskCreatePinnedToCore(usb_client, "g3", 8192, NULL, 6, NULL, 1) != pdPASS) {
        publish("host_error");
        usb_host_client_deregister(client);
        usb_host_uninstall();
        vTaskDelete(NULL);
        return;
    }
    for (;;) {
        uint32_t flags;
        if (usb_host_lib_handle_events(portMAX_DELAY, &flags) != ESP_OK)
            vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void fb_usb_start(QueueHandle_t state)
{
    snapshots = state;
    progress = xQueueCreate(1, sizeof(g3_progress_t));
    requests = xQueueCreate(1, sizeof(g3_request_t));
    ESP_ERROR_CHECK(progress && requests ? ESP_OK : ESP_ERR_NO_MEM);
    publish("starting");
    if (xTaskCreatePinnedToCore(usb_daemon, "usb_host", 4096, NULL, 7, NULL, 1) != pdPASS)
        publish("host_error");
}
