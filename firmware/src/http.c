#include "bridge.h"
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "psa/crypto.h"

extern const char page[] asm("_binary_index_html_start");

// All HTTP handlers run serially in the same task on core 0. Only the current
// USB snapshot crosses cores. No USB callback can access the upload buffer.
static QueueHandle_t snapshots;
static uint8_t *cache;
static image_t current;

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
    char json[1152];
    int n = snprintf(json, sizeof(json),
        "{\"version\":\"" FB_VERSION "\",\"state\":\"%s\",\"vid\":%u,\"pid\":%u,"
        "\"revision\":%u,\"in\":%u,\"out\":%u,\"product\":\"%s\",\"identity\":\"%s\","
        "\"connections\":%u,\"attempts\":%u,\"reports\":%u,\"psram\":%u,"
        "\"capacity\":%u,\"size\":%u,\"sha256\":\"%s\",\"filename\":\"%s\","
        "\"footer\":\"%s\",\"tag\":\"%s\"}",
        d.state, d.vid, d.pid, d.revision, d.hid.in, d.hid.out, d.product, d.identity,
        d.connections, d.attempts, d.reports,
        (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM), cache ? FB_CAPACITY : 0u,
        (unsigned)current.size, current.sha256, current.filename,
        current.footer ? current.footer : "", current.label);
    if (n < 0 || (size_t)n >= sizeof(json)) return httpd_resp_send_500(req);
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

static esp_err_t clear(httpd_req_t *req)
{
    if (!local_action(req) || req->content_len) return reject(req, "400 Bad Request", "请求无效");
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

static esp_err_t upload(httpd_req_t *req)
{
    char mime[40];
    if (!local_action(req) ||
        httpd_req_get_hdr_value_str(req, "Content-Type", mime, sizeof(mime)) != ESP_OK ||
        strcmp(mime, "application/octet-stream"))
        return reject(req, "400 Bad Request", "请从本机页面上传 BIN 文件");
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
    fb_check_footer(&current, cache, check_md5);
    ESP_LOGI("bridge", "Upload verified: %u bytes", (unsigned)size);
    return status(req);
}

esp_err_t fb_http_start(QueueHandle_t state)
{
    snapshots = state;
    if (psa_crypto_init() == PSA_SUCCESS)
        cache = heap_caps_malloc(FB_CAPACITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.core_id = 0;
    config.stack_size = 8192;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 6;
    httpd_handle_t server;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) return err;
    const httpd_uri_t routes[] = {
        { .uri = "/", .method = HTTP_GET, .handler = home },
        { .uri = "/api/status", .method = HTTP_GET, .handler = status },
        { .uri = "/api/image", .method = HTTP_POST, .handler = upload },
        { .uri = "/api/clear", .method = HTTP_POST, .handler = clear },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        err = httpd_register_uri_handler(server, &routes[i]);
        if (err != ESP_OK) {
            httpd_stop(server);
            return err;
        }
    }
    return ESP_OK;
}
