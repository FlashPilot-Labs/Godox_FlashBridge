#include "bridge.h"
#include "slots.h"
#include "preset.h"
#include "nvs.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "psa/crypto.h"

extern const char page[] asm("_binary_index_html_start");

extern const char hash_js[] asm("_binary_hash_js_start");
extern const char ui_js[] asm("_binary_ui_js_start");
extern const char analysis_js[] asm("_binary_analysis_js_start");
extern const char firmware_js[] asm("_binary_firmware_js_start");
extern const char profiles[] asm("_binary_devices_json_start");
extern const char worker_js[] asm("_binary_worker_js_start");

// Only the dedicated worker receives the SyncPilot device profiles.
static esp_err_t script(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/javascript; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (!strcmp(req->uri, "/hash.js")) return httpd_resp_sendstr(req, hash_js);
    if (!strcmp(req->uri, "/sync.js")) return httpd_resp_sendstr(req, ui_js);
    const char *parts[] = {hash_js, analysis_js, firmware_js, "\nconst PROFILES=", profiles, ";\n", worker_js};
    for (size_t i = 0; i < sizeof(parts)/sizeof(parts[0]); ++i)
        if (httpd_resp_sendstr_chunk(req, parts[i]) != ESP_OK) return ESP_FAIL;
    return httpd_resp_send_chunk(req, NULL, 0);
}

// HTTP is serialized on core 0. The queued job owns the immutable cache
// until the USB task publishes a terminal snapshot.
static QueueHandle_t snapshots;
static uint8_t *cache;
static image_t current;
static char token[17];
static httpd_handle_t bridge_server;
static char wifi_rev[9], slot_rev[9];
static fb_library_t library;

static void new_slot_revision(void)
{
    snprintf(slot_rev, sizeof(slot_rev), "%08x", (unsigned)esp_random());
}

static void new_revision(void)
{
    snprintf(wifi_rev, sizeof(wifi_rev), "%08x", (unsigned)esp_random());
}

static const char *blocker(const device_t *dev, const g3_progress_t *p)
{
    if (p->active) return "busy";
    if (p->connection && p->connection == dev->connections && dev->vid) return "replug";
    return g3_blocker(dev, &current, cache);
}

static esp_err_t home(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    return httpd_resp_sendstr(req, page);
}

static esp_err_t status(httpd_req_t *req)
{
    device_t d = { .state = "starting" };
    xQueuePeek(snapshots, &d, 0);
    static const char *errors[] = {"", "timeout", "io", "removed", "reply", "changed"};
    g3_progress_t p = fb_progress();
    bool same = current.size && !strcmp(p.token, token);
    char ssid[FB_SSID_MAX * 2 + 1];
    fb_ap_json_name(fb_ap_current(), ssid);
    // Only the HTTP task formats a response. Keep the directory off its stack.
    static char json[1536 + FB_SLOT_COUNT * 320];
    int n = snprintf(json, sizeof(json),
        "{\"version\":\"" FB_VERSION "\",\"state\":\"%s\",\"vid\":%u,\"pid\":%u,"
        "\"revision\":%u,\"in\":%u,\"out\":%u,\"product\":\"%s\",\"identity\":\"%s\","
        "\"connections\":%u,\"attempts\":%u,\"reports\":%u,\"psram\":%u,"
        "\"capacity\":%u,\"size\":%u,\"sha256\":\"%s\",\"filename\":\"%s\","
        "\"footer\":\"%s\",\"tag\":\"%s\",\"token\":\"%s\",\"blocked\":\"%s\","
        "\"phase\":\"%s\",\"active\":%s,\"confirmed\":%u,\"total\":%u,\"error\":\"%s\","
        "\"ssid\":\"%s\",\"wifiRev\":\"%s\",\"slotRev\":\"%s\","
        "\"space\":%u,\"pool\":%u,\"slots\":[",
        d.state, d.vid, d.pid, d.revision, d.hid.in, d.hid.out, d.product, d.identity,
        d.connections, d.attempts, d.reports,
        (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM), cache ? FB_CAPACITY : 0u,
        (unsigned)current.size, current.sha256, current.filename,
        current.footer ? current.footer : "", current.label, current.size ? token : "", blocker(&d,&p),
        same ? p.phase : "idle", p.active ? "true" : "false", same ? p.confirmed : 0u,
        same ? p.total : (unsigned)((current.body_size + G3_BLOCK - 1) / G3_BLOCK),
        same ? errors[p.error] : "", ssid, wifi_rev, slot_rev,
        (unsigned)fb_free_bytes(&library), library.disk ? FB_POOL_BLOCKS * FB_EXTENT : 0u);
    if (n < 0 || (size_t)n >= sizeof(json)) return httpd_resp_send_500(req);
    for (unsigned i = 0; library.disk && i < FB_SLOT_COUNT; ++i) {
        const fb_entry_t *e = &library.dir.entry[i];
        const char *comma = i ? "," : "";
        int len = e->size ? snprintf(json + n, sizeof(json) - n,
            "%s{\"size\":%u,\"filename\":\"%s\",\"sha256\":\"%s\"}",
            comma, (unsigned)e->size, e->filename, e->sha256) :
            snprintf(json + n, sizeof(json) - n, "%snull", comma);
        if (len < 0 || (size_t)len >= sizeof(json) - n) return httpd_resp_send_500(req);
        n += len;
    }
    if ((size_t)n + 3 > sizeof(json)) return httpd_resp_send_500(req);
    memcpy(json + n, "]}", 3);
    n += 2;
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, n);
}

static esp_err_t reject(httpd_req_t *req, const char *code, const char *msg)
{
    httpd_resp_set_status(req, code);
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_sendstr(req, msg);
    return ESP_FAIL; // Discard any unread request body by closing the connection.
}

static bool local_action(httpd_req_t *req)
{
    char header[12];
    return httpd_req_get_hdr_value_str(req, "X-FlashBridge", header, sizeof(header)) == ESP_OK
        && strcmp(header, "1") == 0;
}

static void reset_wifi(void *unused)
{
    (void)unused;
    if (fb_progress().active) return;
    const fb_ap_t *defaults = fb_ap_defaults();
    if (fb_ap_store(defaults) == ESP_OK && fb_ap_apply(defaults) == ESP_OK) {
        new_revision();
        ESP_LOGI("bridge", "Hotspot defaults restored");
    } else ESP_LOGE("bridge", "Cannot restore hotspot settings");
}

void fb_http_reset_wifi(void)
{
    // Queue on the HTTP task so the button and the start route cannot race.
    if (bridge_server && httpd_queue_work(bridge_server, reset_wifi, NULL) != ESP_OK)
        ESP_LOGW("bridge", "Cannot queue hotspot reset");
}

static esp_err_t wifi_settings(httpd_req_t *req)
{
    bool reset = !strcmp(req->uri, "/api/wifi/reset");
    if (!local_action(req) || (reset ? req->content_len != 0 :
        (req->content_len < 2 || req->content_len > FB_WIFI_MAX)))
        return reject(req, "400 Bad Request", "热点设置格式无效");
    if (fb_progress().active) return reject(req, "409 Conflict", "升级期间不能修改热点");
    char revision[sizeof(wifi_rev)];
    if (httpd_req_get_hdr_value_str(req, "X-WiFi-Rev", revision, sizeof(revision)) != ESP_OK ||
        strcmp(revision, wifi_rev)) return reject(req, "409 Conflict", "热点设置已变化，请刷新后重试");
    uint8_t body[FB_WIFI_MAX];
    size_t n = 0;
    while (n < req->content_len) {
        int count = httpd_req_recv(req, (char *)body + n, req->content_len - n);
        if (count <= 0) return reject(req, "408 Request Timeout", "请求中断，请重新提交");
        n += (size_t)count;
    }
    fb_ap_t next;
    if (reset) next = *fb_ap_defaults();
    else if (!fb_ap_parse(&next, fb_ap_current(), body, n))
        return reject(req, "400 Bad Request", "请检查热点名称和密码格式");
    if (fb_ap_store(&next) != ESP_OK)
        return reject(req, "500 Internal Server Error", "保存失败，热点未切换");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    esp_err_t sent = httpd_resp_sendstr(req, "ok");
    // Give the phone time to receive the response. No start request can be
    // serviced until this handler returns. The PSRAM cache stays intact.
    vTaskDelay(pdMS_TO_TICKS(900));
    if (fb_ap_apply(&next) == ESP_OK) new_revision();
    return sent;
}

static esp_err_t clear(httpd_req_t *req)
{
    if (!local_action(req) || req->content_len) return reject(req, "400 Bad Request", "请求无效");
    if (fb_progress().active) return reject(req, "409 Conflict", "升级中，不能清除固件");
    if (cache) memset(cache, 0, FB_CAPACITY);
    current = (image_t){0};
    return status(req);
}

static bool check_md5(const uint8_t *data, size_t size, const uint8_t *reference)
{
    uint8_t hash[16];
    size_t n = 0;
    return psa_hash_compute(PSA_ALG_MD5, data, size, hash, sizeof(hash), &n) == PSA_SUCCESS
        && n == sizeof(hash) && !memcmp(hash, reference, sizeof(hash));
}

static void publish_image(void)
{
    fb_check_footer(&current, cache, check_md5);
    snprintf(token, sizeof(token), "%08x%08x", (unsigned)esp_random(), (unsigned)esp_random());
}

static esp_err_t stream_slot(httpd_req_t *req, unsigned index)
{
    // The serialized HTTP handler pins this directory revision for the transfer.
    // The phone checks the length and stored digest before processing the copy.
    uint8_t *buf = malloc(FB_PAGE_SIZE);
    if (!buf) return reject(req, "503 Service Unavailable", "内存不足，稍后重试");
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    size_t size = library.dir.entry[index].size;
    esp_err_t result = ESP_OK;
    for (size_t pos = 0; pos < size; pos += FB_PAGE_SIZE) {
        size_t n = size - pos < FB_PAGE_SIZE ? size - pos : FB_PAGE_SIZE;
        if (!fb_read_chunk(&library, index, pos, buf, n) ||
            httpd_resp_send_chunk(req, (char *)buf, n) != ESP_OK) {
            result = ESP_FAIL;
            break;
        }
    }
    free(buf);
    return result == ESP_OK ? httpd_resp_send_chunk(req, NULL, 0) : result;
}

// Each slot is an independent versioned NVS value. No preset data in status or logs.
static esp_err_t presets(httpd_req_t *req)
{
    static char revision[9];
    char action[32];
    if (!local_action(req) ||
        httpd_req_get_hdr_value_str(req, "X-Preset-Action", action, sizeof(action)) != ESP_OK)
        return reject(req, "400 Bad Request", "方案请求无效");
    if (fb_progress().active) return reject(req, "409 Conflict", "升级期间不能操作方案");
    bool list = !strcmp(action, "list"), save = !strncmp(action, "save/", 5);
    int selected = -1;
    if (!list && *revision) {
        for (unsigned i = 0; i < FB_PRESET_COUNT; ++i) {
            char expected[32];
            snprintf(expected, sizeof(expected), "%s/%u/%s", save ? "save" : "delete", i + 1, revision);
            if (!strcmp(action, expected)) selected = (int)i;
        }
    }
    if (!list && selected < 0) return reject(req, "409 Conflict", "方案已变化，请重新打开方案管理");
    fb_preset_t incoming;
    if (req->content_len != (save ? sizeof(incoming) : 0))
        return reject(req, "400 Bad Request", "方案长度无效");
    if (save) {
        size_t n = 0;
        while (n < sizeof(incoming)) {
            int got = httpd_req_recv(req, (char *)&incoming + n, sizeof(incoming) - n);
            if (got <= 0) return reject(req, "408 Request Timeout", "方案接收失败");
            n += got;
        }
        if (!fb_preset_valid(&incoming)) return reject(req, "400 Bad Request", "方案内容无效");
    }
    nvs_handle_t h;
    if (nvs_open("flashbridge", NVS_READWRITE, &h) != ESP_OK)
        return reject(req, "503 Service Unavailable", "方案存储不可用");
    const char *keys[FB_PRESET_COUNT] = {"sp1_1", "sp1_2", "sp1_3", "sp1_4", "sp1_5"};
    esp_err_t err = ESP_OK;
    if (!list) {
        err = save ? nvs_set_blob(h, keys[selected], &incoming, sizeof(incoming))
                   : nvs_erase_key(h, keys[selected]);
        if (err == ESP_OK) err = nvs_commit(h);
        revision[0] = 0;  // Even an uncertain write must invalidate stale forms.
    }
    struct {
        char rev[8];
        fb_preset_t slots[FB_PRESET_COUNT];
    } reply = {0};
    for (unsigned i = 0; err == ESP_OK && i < FB_PRESET_COUNT; ++i) {
        fb_preset_t *p = &reply.slots[i];
        size_t len = sizeof(*p);
        err = nvs_get_blob(h, keys[i], p, &len);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        else if (err == ESP_OK && (len != sizeof(*p) || !fb_preset_valid(p))) err = ESP_FAIL;
    }
    nvs_close(h);
    if (err != ESP_OK || (save && memcmp(&incoming, &reply.slots[selected], sizeof(incoming))) ||
        (!list && !save && reply.slots[selected].count))
        return reject(req, "500 Internal Server Error", "请重新打开方案管理，核对存储结果");
    if (!*revision) snprintf(revision, sizeof(revision), "%08x", (unsigned)esp_random());
    memcpy(reply.rev, revision, sizeof(reply.rev));
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)&reply, sizeof(reply));
}

// Bind the slot, directory revision and selected file to the user's action.
// A stale page must never overwrite another file or restore an old approval.
static esp_err_t slot_action(httpd_req_t *req)
{
    char supplied[48], expected[48];
    if (!local_action(req) || req->content_len ||
        httpd_req_get_hdr_value_str(req, "X-Slot-Action", supplied, sizeof(supplied)) != ESP_OK)
        return reject(req, "400 Bad Request", "槽位请求无效");
    if (fb_progress().active) return reject(req, "409 Conflict", "升级期间不能操作槽位");
    if (!library.disk) return reject(req, "503 Service Unavailable", "固件库不可用，请检查分区或重新启动");
    if (!cache) return reject(req, "503 Service Unavailable", "PSRAM 缓存不可用");
    for (unsigned i = 0; i < FB_SLOT_COUNT; ++i) {
        const fb_entry_t *e = &library.dir.entry[i];
        snprintf(expected, sizeof(expected), "save/%u/%s/%s", i + 1, slot_rev, token);
        if (current.size && !strcmp(supplied, expected)) {
            if (!current.body_size) return reject(req, "422 Unprocessable Content", "固件尾部校验失败");
            fb_save_result_t result = fb_save(&library, i, &current, cache);
            if (result == FB_FULL)
                return reject(req, "409 Conflict", "空间不足。覆盖也需要足够空闲空间，请先删除不需要的固件");
            if (result == FB_BAD_IMAGE) {
                current = (image_t){0};
                return reject(req, "422 Unprocessable Content", "缓存校验失败，请重新上传");
            }
            if (result != FB_SAVED)
                return reject(req, "500 Internal Server Error", "保存未确认，请重启后核对槽位");
            new_slot_revision();
            return status(req);
        }
        if (!e->size) continue;
        snprintf(expected, sizeof(expected), "read/%u/%s", i + 1, slot_rev);
        if (!strcmp(supplied, expected)) return stream_slot(req, i);
        snprintf(expected, sizeof(expected), "load/%u/%s/%s", i + 1, slot_rev, current.size ? token : "-");
        if (!strcmp(supplied, expected)) {
            if (!fb_load(&library, i, &current, cache))
                return reject(req, "422 Unprocessable Content", "读取或校验失败，缓存已清空，请重新上传");
            publish_image();
            return status(req);
        }
        snprintf(expected, sizeof(expected), "delete/%u/%s", i + 1, slot_rev);
        if (!strcmp(supplied, expected)) {
            if (!fb_remove(&library, i))
                return reject(req, "500 Internal Server Error", "删除未确认，请重启后核对槽位");
            new_slot_revision();
            return status(req);
        }
    }
    return reject(req, "409 Conflict", "槽位或当前固件已变化，请刷新后再试");
}

static esp_err_t upload(httpd_req_t *req)
{
    char mime[40];
    if (!local_action(req) ||
        httpd_req_get_hdr_value_str(req, "Content-Type", mime, sizeof(mime)) != ESP_OK ||
        strcmp(mime, "application/octet-stream"))
        return reject(req, "400 Bad Request", "请从本机页面上传 BIN 文件");
    if (fb_progress().active) return reject(req, "409 Conflict", "升级中，不能更换固件");
    if (!cache) return reject(req, "503 Service Unavailable", "PSRAM 缓存不可用");
    const size_t size = req->content_len;
    if (size == 0 || size > FB_CAPACITY)
        return reject(req, "413 Payload Too Large", "文件为空或超出 4 MiB");

    char expected[65];
    if (httpd_req_get_hdr_value_str(req, "X-File-SHA256", expected, sizeof(expected)) != ESP_OK ||
        !fb_valid_sha256(expected))
        return reject(req, "400 Bad Request", "缺少文件校验信息，请刷新网页后重试");
    char filename[FB_NAME_MAX + 1];
    if (httpd_req_get_hdr_value_str(req, "X-File-Name", filename, sizeof(filename)) != ESP_OK)
        filename[0] = 0;

    // Invalidate before overwriting. Neither a timeout nor an incomplete hash
    // can make a mixture of bytes from two requests appear as a valid image.
    current = (image_t){0};
    size_t count = 0;
    int64_t deadline = esp_timer_get_time() + 90000000;
    while (count < size) {
        size_t len = size - count;
        if (len > 4096) len = 4096;
        int n = httpd_req_recv(req, (char *)cache + count, len);
        if (n <= 0 || esp_timer_get_time() > deadline)
            return reject(req, "408 Request Timeout", "上传中断，请重试");
        count += (size_t)n;
    }
    uint8_t hash[32];
    size_t written = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, cache, size, hash, sizeof(hash), &written)
        != PSA_SUCCESS || written != sizeof(hash))
        return reject(req, "500 Internal Server Error", "无法核对文件，请重新上传");
    if (!fb_accept_image(&current, size, hash, expected))
        return reject(req, "422 Unprocessable Content", "上传内容与手机文件不一致，已丢弃，请重新上传");
    fb_printable(current.filename, sizeof(current.filename), (const uint8_t *)filename, strlen(filename), 1);
    publish_image();
    ESP_LOGI("bridge", "Upload verified: %u bytes", (unsigned)size);
    return status(req);
}

static esp_err_t start_job(httpd_req_t *req)
{
    if (!local_action(req) || req->content_len) return reject(req, "400 Bad Request", "请求无效");
    device_t dev = { .state = "waiting" };
    xQueuePeek(snapshots, &dev, 0);
    g3_progress_t p = fb_progress();
    if (blocker(&dev, &p)[0]) return reject(req, "409 Conflict", "无法开始升级，请刷新并核对设备和固件");
    char supplied[128], expected[128];
    snprintf(expected, sizeof(expected), "%u/%s/%s/%s", dev.connections, token,
             current.sha256, dev.identity[0] ? "tagged" : "manual-x3s");
    if (httpd_req_get_hdr_value_str(req, "X-Confirm", supplied, sizeof(supplied)) != ESP_OK ||
        strcmp(supplied, expected)) return reject(req, "409 Conflict", "确认已失效，请重新核对设备和固件");

    uint8_t hash[32];
    size_t written = 0;
    image_t verified;
    if (psa_hash_compute(PSA_ALG_SHA_256, cache, current.size, hash, sizeof(hash), &written)
        != PSA_SUCCESS || written != sizeof(hash) ||
        !fb_accept_image(&verified, current.size, hash, current.sha256)) {
        current = (image_t){0};
        return reject(req, "422 Unprocessable Content", "缓存校验失败，请重新上传");
    }
    g3_request_t job = { .connection = dev.connections, .data = cache, .image = current,
                         .modern = dev.identity[0] != 0 };
    memcpy(job.token, token, sizeof(token));
    if (!fb_enqueue(&job)) return reject(req, "409 Conflict", "已有升级任务，请刷新页面查看进度");
    return status(req);
}

esp_err_t fb_http_start(QueueHandle_t state)
{
    snapshots = state;
    new_revision();
    if (psa_crypto_init() == PSA_SUCCESS)
        cache = heap_caps_malloc(FB_CAPACITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    new_slot_revision();
    if (cache && fb_storage_init(&library))
        ESP_LOGI("bridge", "Firmware library: %u slots, %u free bytes", FB_SLOT_COUNT, (unsigned)fb_free_bytes(&library));
    else ESP_LOGW("bridge", "Firmware library unavailable");
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = 0;
    config.max_uri_handlers = 12;
    config.stack_size = 10240;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 6;
    httpd_handle_t server;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) return err;
    const httpd_uri_t routes[] = {
        { .uri = "/", .method = HTTP_GET, .handler = home },
        { .uri = "/hash.js", .method = HTTP_GET, .handler = script },
        { .uri = "/sync.js", .method = HTTP_GET, .handler = script },
        { .uri = "/sync-worker.js", .method = HTTP_GET, .handler = script },
        { .uri = "/api/presets", .method = HTTP_POST, .handler = presets },
        { .uri = "/api/status", .method = HTTP_GET, .handler = status },
        { .uri = "/api/image", .method = HTTP_POST, .handler = upload },
        { .uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_settings },
        { .uri = "/api/wifi/reset", .method = HTTP_POST, .handler = wifi_settings },
        { .uri = "/api/slots", .method = HTTP_POST, .handler = slot_action },
        { .uri = "/api/start", .method = HTTP_POST, .handler = start_job },
        { .uri = "/api/clear", .method = HTTP_POST, .handler = clear },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        err = httpd_register_uri_handler(server, &routes[i]);
        if (err != ESP_OK) {
            httpd_stop(server);
            return err;
        }
    }
    bridge_server = server;
    return ESP_OK;
}
