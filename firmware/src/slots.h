#pragma once
#include "model.h"

#define FB_SLOT_COUNT 10u
#define FB_EXTENT 65536u
#define FB_POOL_BLOCKS 190u
#define FB_LIBRARY_SIZE ((1u + FB_POOL_BLOCKS) * FB_EXTENT)
#define FB_PAGE_SIZE 4096u

// Every entry is fixed-size on disk. No pointers or host-sized integers.
typedef struct {
    uint32_t size;
    char filename[FB_NAME_MAX + 1], sha256[65];
    uint8_t blocks[FB_CAPACITY / FB_EXTENT];
} fb_entry_t;

typedef struct {
    uint32_t magic, generation;
    fb_entry_t entry[FB_SLOT_COUNT];
    uint8_t digest[32];
} fb_catalog_t;

typedef struct {
    bool (*read)(uint32_t pos, void *data, size_t size);
    bool (*erase)(uint32_t pos, size_t size);
    bool (*write)(uint32_t pos, const void *data, size_t size);
    bool (*hash)(const void *data, size_t size, uint8_t out[32]);
} fb_disk_t;

typedef struct {
    fb_catalog_t dir;
    const fb_disk_t *disk;
} fb_library_t;

typedef enum { FB_SAVED, FB_FULL, FB_BAD_IMAGE, FB_IO_ERROR } fb_save_result_t;

bool fb_mount(fb_library_t *lib, const fb_disk_t *disk);
uint32_t fb_free_bytes(const fb_library_t *lib);
fb_save_result_t fb_save(fb_library_t *lib, unsigned index, const image_t *img, const uint8_t *cache);
// Stream from a directory entry without replacing the pending upgrade image.
bool fb_read_chunk(const fb_library_t *lib, unsigned index, size_t offset, void *dst, size_t len);
bool fb_load(const fb_library_t *lib, unsigned index, image_t *img, uint8_t *cache);
bool fb_remove(fb_library_t *lib, unsigned index);
bool fb_storage_init(fb_library_t *lib);
