#include "slots.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define MAGIC 0x314c4246u  // FBL1
_Static_assert(sizeof(fb_entry_t) == 316 && sizeof(fb_catalog_t) == 3200, "on-disk format");
_Static_assert(FB_POOL_BLOCKS <= 256 && FB_CAPACITY % FB_EXTENT == 0, "extent geometry");

static unsigned blocks(uint32_t n) { return (n + FB_EXTENT - 1) / FB_EXTENT; }
static uint32_t data_offset(unsigned id) { return (1u + id) * FB_EXTENT; }

static bool valid_name(const char *s)
{
    for (unsigned i = 0; i <= FB_NAME_MAX; ++i) {
        if (!s[i]) return true;
        if (s[i] < 32 || s[i] > 126 || s[i] == '"' || s[i] == '\\') return false;
    }
    return false;
}

// Reject misplaced or overlapping extents even when the catalog hash matches.
static bool inventory(const fb_catalog_t *dir, bool used[FB_POOL_BLOCKS])
{
    for (unsigned i = 0; i < FB_SLOT_COUNT; ++i) {
        const fb_entry_t *e = &dir->entry[i];
        if (!e->size) continue;
        if (e->size > FB_CAPACITY || !valid_name(e->filename) ||
            e->sha256[64] || !fb_valid_sha256(e->sha256)) return false;
        for (unsigned j = 0; j < blocks(e->size); ++j) {
            unsigned id = e->blocks[j];
            if (id >= FB_POOL_BLOCKS || used[id]) return false;
            used[id] = true;
        }
    }
    return true;
}

static bool valid(const fb_catalog_t *dir, const fb_disk_t *disk)
{
    uint8_t digest[32];
    bool used[FB_POOL_BLOCKS] = {0};
    return dir->magic == MAGIC && dir->generation &&
           disk->hash(dir, offsetof(fb_catalog_t, digest), digest) &&
           !memcmp(digest, dir->digest, sizeof(digest)) && inventory(dir, used);
}

bool fb_mount(fb_library_t *lib, const fb_disk_t *disk)
{
    memset(lib, 0, sizeof(*lib));
    fb_catalog_t *tmp = malloc(sizeof(*tmp));
    if (!tmp) return false;
    bool blank[2] = {true, true}, first_write = false, ok = true;
    for (unsigned i = 0; i < 2; ++i) {
        if (!disk->read(i * FB_PAGE_SIZE, tmp, sizeof(*tmp))) { ok = false; break; }
        if (valid(tmp, disk) && ((tmp->generation - 1) & 1u) == i) {
            if (tmp->generation > lib->dir.generation) lib->dir = *tmp;
        } else {
            const uint8_t *raw = (const uint8_t *)tmp;
            for (size_t j = 0; j < sizeof(*tmp); ++j)
                if (raw[j] != 0xff) { blank[i] = false; break; }
            // A torn very first commit has no prior catalog to fall back to.
            if (i == 0) {
                const uint32_t initial[] = { MAGIC, 1 };
                first_write = true;
                for (size_t j = 0; j < sizeof(initial); ++j)
                    if (raw[j] != 0xff && raw[j] != ((const uint8_t *)initial)[j])
                        first_write = false;
            }
        }
    }
    free(tmp);
    if (!ok || (!lib->dir.generation && !(blank[1] && (blank[0] || first_write)))) return false;
    lib->disk = disk;
    return true;
}

uint32_t fb_free_bytes(const fb_library_t *lib)
{
    if (!lib->disk) return 0;
    uint32_t free_blocks = FB_POOL_BLOCKS;
    for (unsigned i = 0; i < FB_SLOT_COUNT; ++i)
        free_blocks -= blocks(lib->dir.entry[i].size);
    return free_blocks * FB_EXTENT;
}

// Write the inactive directory last. Keep the old directory and all of its
// data untouched until the new one is fully written and verified.
static bool commit(fb_library_t *lib, unsigned index, const fb_entry_t *entry)
{
    fb_catalog_t *next = malloc(sizeof(*next));
    if (!next) return false;
    *next = lib->dir;
    next->entry[index] = *entry;
    next->magic = MAGIC;
    next->generation++;
    uint32_t pos = (lib->dir.generation & 1u) * FB_PAGE_SIZE;
    const fb_disk_t *disk = lib->disk;
    bool ok = next->generation && disk->hash(next, offsetof(fb_catalog_t, digest), next->digest);
    if (ok) {
        uint8_t expected[32];
        memcpy(expected, next->digest, sizeof(expected));
        ok = disk->erase(pos, FB_PAGE_SIZE) && disk->write(pos, next, sizeof(*next)) &&
             disk->read(pos, next, sizeof(*next)) && valid(next, disk) &&
             !memcmp(expected, next->digest, sizeof(expected));
        if (ok) lib->dir = *next;
        else lib->disk = NULL; // Commit may have succeeded. Remount before reusing space.
    }
    free(next);
    return ok;
}

static bool verified(const fb_disk_t *disk, image_t *img, const uint8_t *cache,
                     size_t n, const char *expected)
{
    uint8_t digest[32];
    return disk->hash(cache, n, digest) && fb_accept_image(img, n, digest, expected);
}

fb_save_result_t fb_save(fb_library_t *lib, unsigned index, const image_t *img, const uint8_t *cache)
{
    if (!lib->disk || index >= FB_SLOT_COUNT) return FB_IO_ERROR;
    image_t checked;
    if (!cache || !img->size || img->size > FB_CAPACITY || !valid_name(img->filename) ||
        !verified(lib->disk, &checked, cache, img->size, img->sha256)) return FB_BAD_IMAGE;
    fb_entry_t e = { .size = (uint32_t)img->size };
    memcpy(e.filename, img->filename, strlen(img->filename) + 1);
    memcpy(e.sha256, img->sha256, sizeof(e.sha256));
    if (fb_free_bytes(lib) < e.size) return FB_FULL;
    bool used[FB_POOL_BLOCKS] = {0};
    if (!inventory(&lib->dir, used)) return FB_IO_ERROR;
    uint8_t *buf = malloc(FB_PAGE_SIZE);
    if (!buf) return FB_IO_ERROR;
    size_t done = 0;
    unsigned id = 0;
    const fb_disk_t *disk = lib->disk;
    bool ok = true;
    for (unsigned i = 0; i < blocks(e.size) && ok; ++i) {
        while (id < FB_POOL_BLOCKS && used[id]) ++id;
        if (id >= FB_POOL_BLOCKS) { ok = false; break; }
        e.blocks[i] = (uint8_t)id;
        uint32_t pos = data_offset(id++);
        ok = disk->erase(pos, FB_EXTENT);
        for (unsigned j = 0; ok && j < FB_EXTENT && done < e.size; j += FB_PAGE_SIZE) {
            size_t n = e.size - done;
            if (n > FB_PAGE_SIZE) n = FB_PAGE_SIZE;
            memcpy(buf, cache + done, n);
            ok = disk->write(pos + j, buf, n) && disk->read(pos + j, buf, n) &&
                 !memcmp(cache + done, buf, n);
            done += n;
        }
    }
    free(buf);
    return ok && done == e.size && commit(lib, index, &e) ? FB_SAVED : FB_IO_ERROR;
}

bool fb_read_chunk(const fb_library_t *lib, unsigned index, size_t offset, void *dst, size_t len)
{
    if (!lib->disk || index >= FB_SLOT_COUNT || !dst || !len) return false;
    const fb_entry_t *e = &lib->dir.entry[index];
    if (offset >= e->size || len > e->size - offset) return false;
    uint8_t *p = dst;
    while (len) {
        size_t within = offset % FB_EXTENT, n = FB_EXTENT - within;
        if (n > len) n = len;
        uint32_t pos = data_offset(e->blocks[offset / FB_EXTENT]) + within;
        if (!lib->disk->read(pos, p, n)) return false;
        offset += n;
        p += n;
        len -= n;
    }
    return true;
}

bool fb_load(const fb_library_t *lib, unsigned index, image_t *img, uint8_t *cache)
{
    *img = (image_t){0};
    if (!lib->disk || index >= FB_SLOT_COUNT || !cache) return false;
    const fb_entry_t *e = &lib->dir.entry[index];
    if (!e->size) return false;
    if (!fb_read_chunk(lib, index, 0, cache, e->size)) return false;
    if (!verified(lib->disk, img, cache, e->size, e->sha256)) return false;
    memcpy(img->filename, e->filename, sizeof(img->filename));
    return true; // Caller re-inspects the G3 footer before publishing.
}

bool fb_remove(fb_library_t *lib, unsigned index)
{
    return lib->disk && index < FB_SLOT_COUNT && lib->dir.entry[index].size &&
           commit(lib, index, &(fb_entry_t){0});
}
