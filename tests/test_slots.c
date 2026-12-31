// Test the production store on a NOR emulator. The adapter forbids writing
// over programmed bytes unless they have actually been erased.
#include "slots.h"
#include <assert.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>

static uint8_t flash[FB_LIBRARY_SIZE], src[FB_CAPACITY], out[FB_CAPACITY];
static fb_library_t lib;
static int cut = -1;
static bool bad_read;
static unsigned programs;
static bool read_at(uint32_t pos, void *p, size_t n)
{
    assert(pos + n <= sizeof(flash));
    memcpy(p, flash + pos, n);
    if (bad_read && pos >= FB_EXTENT) ((uint8_t *)p)[0] ^= 1;
    return true;
}
static bool erase_at(uint32_t pos, size_t n)
{
    assert(pos + n <= sizeof(flash) && pos % 4096 == 0 && n % 4096 == 0);
    if (cut == 0) return false;
    if (cut > 0) --cut;
    memset(flash + pos, 255, n);
    return true;
}
static bool write_at(uint32_t pos, const void *p, size_t n)
{
    assert(pos + n <= sizeof(flash));
    for (size_t i = 0; i < n; ++i) assert(flash[pos + i] == 255);
    ++programs;
    if (cut == 0) { memcpy(flash + pos, p, n / 2); return false; }
    if (cut > 0) --cut;
    memcpy(flash + pos, p, n);
    return true;
}
static bool digest(const void *p, size_t n, uint8_t hash[32])
{
    return SHA256(p, n, hash) != NULL;
}
static const fb_disk_t disk = { read_at, erase_at, write_at, digest };
static void reset(void)
{
    memset(flash, 255, sizeof(flash));
    assert(fb_mount(&lib, &disk));
    assert(fb_free_bytes(&lib) == 190 * 65536u);
}
static image_t sample(size_t n, int byte)
{
    assert(n <= sizeof(src));
    memset(src, byte, n);
    src[n - 1] ^= 17;
    image_t img = { .size = n };
    snprintf(img.filename, sizeof(img.filename), "slot-%d.bin", byte);
    uint8_t hash[32];
    assert(digest(src, n, hash));
    for (unsigned i = 0; i < 32; ++i) sprintf(img.sha256 + 2*i, "%02x", hash[i]);
    return img;
}
static void check(unsigned i, const image_t *expected)
{
    image_t loaded;
    unsigned before = programs;
    assert(fb_load(&lib, i, &loaded, out));
    assert(loaded.size == expected->size && !strcmp(loaded.sha256, expected->sha256));
    assert(!strcmp(loaded.filename, expected->filename) && before == programs);
}
int main(int argc, char **argv)
{
    reset();
    image_t img, loaded;
    for (unsigned i = 0; i < FB_SLOT_COUNT; ++i) {
        img = sample(1012268, i);
        assert(fb_save(&lib, i, &img, src) == FB_SAVED);
        assert(fb_mount(&lib, &disk));
        check(i, &img);
        assert(!memcmp(src, out, img.size));
    }
    assert(fb_free_bytes(&lib) == 30 * 65536u);
    img = sample(1012268, 99);
    assert(fb_save(&lib, 9, &img, src) == FB_SAVED);
    assert(fb_mount(&lib, &disk));
    check(9, &img);
    assert(fb_remove(&lib, 1) && fb_remove(&lib, 3));
    assert(!fb_remove(&lib, 1) && !fb_remove(&lib, 10));
    assert(!fb_load(&lib, 3, &loaded, out) && !loaded.size);
    assert(fb_save(&lib, 10, &img, src) == FB_IO_ERROR);
    img = sample(35 * FB_EXTENT + 1, 77);
    assert(fb_save(&lib, 1, &img, src) == FB_SAVED);
    check(1, &img); // non-contiguous allocation
    memset(out, 0, img.size);
    assert(!fb_read_chunk(&lib, 1, img.size, out, 1));
    assert(!fb_read_chunk(&lib, 1, img.size - 1, out, 2));
    assert(!fb_read_chunk(&lib, 3, 0, out, 1));
    for (unsigned pos = 0; pos < img.size; pos += 4081) {
        unsigned n = img.size - pos < 4081 ? img.size - pos : 4081;
        assert(fb_read_chunk(&lib, 1, pos, out + pos, n));
    }
    assert(!memcmp(src, out, img.size));
    assert(!memcmp(src, out, img.size));
    assert(fb_save(&lib, 3, &img, src) == FB_FULL);
    unsigned before = programs;
    assert(fb_save(&lib, 1, &img, src) == FB_FULL && programs == before);
    check(1, &img);
    reset();
    img = sample(FB_CAPACITY, 29);
    assert(fb_save(&lib, 0, &img, src) == FB_SAVED);
    check(0, &img);
    src[256] ^= 1;
    assert(fb_save(&lib, 1, &img, src) == FB_BAD_IMAGE);
    flash[FB_EXTENT + 4] ^= 1;
    assert(!fb_load(&lib, 0, &loaded, out) && !loaded.size);

    // Power loss during erase, page program and directory flip.
    for (int step = 0; step < 5; ++step) {
        reset();
        image_t old = sample(4097, 1);
        assert(fb_save(&lib, 2, &old, src) == FB_SAVED);
        img = sample(4097, 2);
        cut = step;
        assert(fb_save(&lib, 2, &img, src) == FB_IO_ERROR);
        cut = -1;
        assert(fb_mount(&lib, &disk));
        check(2, &old);
    }
    reset();
    img = sample(1, 5);
    cut = 3;
    assert(fb_save(&lib, 0, &img, src) == FB_IO_ERROR);
    cut = -1;
    assert(fb_mount(&lib, &disk));
    bad_read = true;
    assert(fb_save(&lib, 0, &img, src) == FB_IO_ERROR);
    bad_read = false;
    assert(fb_save(&lib, 0, &img, src) == FB_SAVED);
    assert(fb_save(&lib, 1, &img, src) == FB_SAVED);
    flash[4096 + 100] ^= 1; // torn latest directory, fall back to previous
    assert(fb_mount(&lib, &disk));
    check(0, &img);
    assert(!fb_load(&lib, 1, &loaded, out));
    flash[100] ^= 1;
    assert(!fb_mount(&lib, &disk) && !lib.disk);
    reset();
    for (int j = 1; j < argc; ++j) {
        FILE *file = fopen(argv[j], "rb");
        assert(file);
        size_t n = fread(src, 1, sizeof(src), file);
        assert(n && fgetc(file) == EOF && !ferror(file));
        fclose(file);
        uint8_t hash[32];
        assert(digest(src, n, hash));
        img = (image_t){ .size = n };
        for (unsigned i = 0; i < 32; ++i) sprintf(img.sha256 + 2*i, "%02x", hash[i]);
        assert(fb_save(&lib, 0, &img, src) == FB_SAVED);
        assert(fb_mount(&lib, &disk));
        check(0, &img);
        assert(!memcmp(src, out, n));
    }
    printf("Slots: 10/10, max file, fragmentation, power loss, corruption, %d real files OK\n", argc - 1);
    return 0;
}
