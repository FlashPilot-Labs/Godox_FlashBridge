#include "slots.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "psa/crypto.h"

static const esp_partition_t *store;
static bool read_at(uint32_t pos, void *buf, size_t n)
{
    return esp_partition_read(store, pos, buf, n) == ESP_OK;
}
static bool erase_at(uint32_t pos, size_t n)
{
    bool ok = esp_partition_erase_range(store, pos, n) == ESP_OK;
    vTaskDelay(1); // Let the idle and Wi-Fi tasks run during long saves.
    return ok;
}
static bool write_at(uint32_t pos, const void *buf, size_t n)
{
    return esp_partition_write(store, pos, buf, n) == ESP_OK;
}
static bool digest(const void *buf, size_t n, uint8_t out[32])
{
    size_t bytes = 0;
    return psa_hash_compute(PSA_ALG_SHA_256, buf, n, out, 32, &bytes) == PSA_SUCCESS && bytes == 32;
}

bool fb_storage_init(fb_library_t *lib)
{
    static const fb_disk_t disk = { read_at, erase_at, write_at, digest };
    store = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "firmwares");
    return store && store->address == 0x410000 && store->size == FB_LIBRARY_SIZE &&
           fb_mount(lib, &disk);
}
