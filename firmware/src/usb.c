#include "bridge.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "usb/usb_host.h"

static const char *TAG = "usb";
static QueueHandle_t snapshots;
static usb_host_client_handle_t client;
static device_t dev;

typedef struct {
    usb_device_handle_t handle;
    usb_transfer_t *rx, *tx;
    bool reading, writing, claimed, gone, probing, stopping;
    int64_t retry_at, deadline;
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

static void done(usb_transfer_t *t)
{
    link_t *l = &link_state;
    if (t == l->rx) l->reading = false;
    else l->writing = false;
    if (!l->probing || l->gone) return;
    if (t->status != USB_TRANSFER_STATUS_COMPLETED) {
        l->probing = false;
        publish("io_error");
        return;
    }
    if (t == l->rx) {
        ++dev.reports;
        if (g3_identity(t->data_buffer, t->actual_num_bytes, dev.identity)) {
            l->probing = false;
            publish("identified");
        }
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
    int64_t now = esp_timer_get_time();
    if (now >= l->deadline || dev.reports >= 8) {
        l->probing = false;
        publish(dev.reports ? "invalid_reply" : "no_reply");
        return;
    }
    if (!l->reading) l->reading = submit(l->rx, dev.hid.in);
    if (!l->reading) {
        l->probing = false;
        publish("io_error");
        return;
    }
    if (!l->writing && dev.attempts < 2 && now >= l->retry_at) {
        // The only outgoing application message in this build is G3's identity query.
        g3_query(l->tx->data_buffer);
        l->writing = submit(l->tx, dev.hid.out);
        if (!l->writing) {
            l->probing = false;
            publish("io_error");
            return;
        }
        ++dev.attempts;
        l->retry_at = now + 350000;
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
static void finish_probe(void)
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

static void usb_client(void *arg)
{
    link_t *l = &link_state;
    while (true) {
        if (pending_addr && !l->handle) {
            uint8_t addr = pending_addr;
            pending_addr = 0;
            inspect(addr);
        }
        if (l->gone) l->probing = false;
        if (l->probing) service_probe();
        if (l->handle && !l->probing) finish_probe();
        bool active = l->probing || l->gone || l->claimed || pending_addr;
        esp_err_t err = usb_host_client_handle_events(client, active ? pdMS_TO_TICKS(20) : portMAX_DELAY);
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
    if (xTaskCreatePinnedToCore(usb_client, "g3", 5120, NULL, 6, NULL, 1) != pdPASS) {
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
    publish("starting");
    if (xTaskCreatePinnedToCore(usb_daemon, "usb_host", 4096, NULL, 7, NULL, 1) != pdPASS)
        publish("host_error");
}
