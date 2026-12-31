#include "preset.h"
#include "hotspot.h"

bool fb_preset_valid(const fb_preset_t *p)
{
    unsigned k = p->lo | ((unsigned)p->hi << 8);
    if (k < 8190 || k == 50024 || !p->count || p->count > sizeof(p->ids)) return false;
    bool used[100] = {false};
    for (unsigned i = 0; i < 100; i++) {
        if (i && k / i == k / (i + 1)) return false;
        unsigned id = p->ids[i];
        if (i < p->count) {
            if (id >= 100 || used[id]) return false;
            used[id] = true;
        } else if (id) return false;
    }
    size_t n = sizeof(p->name);
    while (n && !p->name[n - 1]) n--;
    return fb_valid_name(p->name, n);
}
