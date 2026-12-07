/* See ring.h. */
#include "ring.h"

#include <string.h>

void rg_init(rg_t *r, rg_item_t *mem, uint32_t cap)
{
    r->mem = mem;
    r->cap = cap;
    r->head = r->count = 0;
}

void rg_push(rg_t *r, const rg_item_t *it)
{
    r->mem[r->head] = *it;
    r->head = (r->head + 1) % r->cap;
    if (r->count < r->cap) r->count++;
}

uint32_t rg_count(const rg_t *r) { return r->count; }

bool rg_at(const rg_t *r, uint32_t i, rg_item_t *out)
{
    if (i >= r->count) return false;
    *out = r->mem[(r->head + r->cap - r->count + i) % r->cap];
    return true;
}

static uint8_t *u32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
    return p + 4;
}

static uint8_t *f32le(uint8_t *p, float f)
{
    uint32_t v;
    memcpy(&v, &f, 4);
    return u32le(p, v);
}

size_t rg_frame(const rg_item_t *it, uint16_t n, uint8_t *out, size_t cap)
{
    size_t need = RG_FRAME_HDR + (size_t)n * RG_FRAME_ITEM;
    if (cap < need) return 0;
    uint8_t *p = out;
    *p++ = 1;
    p = u32le(p, n ? it[0].seq : 0);
    *p++ = (uint8_t)n;
    *p++ = (uint8_t)(n >> 8);
    for (uint16_t i = 0; i < n; i++) {
        p = f32le(p, it[i].v);
        p = f32le(p, it[i].sec);
        *p++ = it[i].flags;
        uint32_t step = i ? it[i].seq - it[i - 1].seq : 0;
        *p++ = (uint8_t)(step > 255 ? 255 : step);
    }
    return need;
}
