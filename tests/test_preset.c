#include "preset.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    fb_preset_t p = {.count = 2, .ids = {1,25}, .name = "影棚"};
    unsigned accepted = 0;
    for (unsigned k = 0; k <= 65535; k++) {
        p.lo = k & 255;
        p.hi = k >> 8;
        accepted += fb_preset_valid(&p);
    }
    assert(accepted == 56820);
    assert(fb_preset_valid(&p));
    p.count = 0; assert(!fb_preset_valid(&p));
    p.count = 101; assert(!fb_preset_valid(&p));
    p.count = 100;
    for (unsigned i = 0; i < 100; i++) p.ids[i] = 99 - i;
    assert(fb_preset_valid(&p));
    p.ids[0] = 100; assert(!fb_preset_valid(&p));
    p.ids[0] = 0; assert(!fb_preset_valid(&p));
    p.ids[0] = 99;
    memset(p.name, 'a', sizeof p.name); assert(fb_preset_valid(&p));
    p.name[31] = 0xe4; assert(!fb_preset_valid(&p));
    memset(p.name, 0, sizeof p.name); assert(!fb_preset_valid(&p));
    puts("Presets: 65536 K values, UTF-8 and ordered IDs OK");
    return 0;
}
