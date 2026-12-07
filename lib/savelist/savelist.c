/* See savelist.h. */
#include "savelist.h"

#include <string.h>

/* Not time-critical: size over speed (the meter build is -O2, and the image
 * must fit 18 bootloader packs; linker/app.ld). */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("Os")
#endif

#define EMPTY     0xFFFFFFFFu
#define META_TAG  0x5Au
#define META_DEL  0xD1000000u

static uint32_t page_addr(uint32_t p) { return SAVE_BASE + p * SAVE_PAGE; }
static uint32_t slot_addr(uint32_t k)
{
    return page_addr(k / SAVE_PER_PAGE) + SAVE_HDR + (k % SAVE_PER_PAGE) * SAVE_ENTRY;
}

/* Our own address guard, independent of the HAL's. */
static bool in_region(uint32_t addr, uint32_t n) { return addr >= SAVE_BASE && addr + n <= SAVE_END; }

static uint32_t rd(const savelist_t *s, uint32_t addr)
{
    uint32_t v = EMPTY;
    if (in_region(addr, 4)) s->io->read(addr, &v, 4);
    return v;
}

static int prog(const savelist_t *s, uint32_t addr, uint32_t v)
{
    if (!in_region(addr, 4) || (addr & 3u)) return -1;
    return s->io->program_word(addr, v);
}

static int erase(const savelist_t *s, uint32_t p)
{
    if (p >= SAVE_NPAGES) return -1;
    return s->io->erase_page(page_addr(p));
}

static bool read_hdr(const savelist_t *s, uint32_t p, uint32_t *list, uint32_t *idx)
{
    uint32_t a = page_addr(p);
    if (rd(s, a + 12) != SAVE_MAGIC) return false;
    *list = rd(s, a);
    *idx = rd(s, a + 4);
    return true;
}

static int write_hdr(savelist_t *s, uint32_t p)
{
    uint32_t a = page_addr(p);
    if (erase(s, p)) return -1;
    if (prog(s, a, s->list) || prog(s, a + 4, p)) return -1;
    return prog(s, a + 12, SAVE_MAGIC);             /* last: the page now counts */
}

static bool slot_empty(const savelist_t *s, uint32_t k)
{
    uint32_t a = slot_addr(k);
    return rd(s, a) == EMPTY && rd(s, a + 4) == EMPTY && rd(s, a + 8) == EMPTY;
}

bool save_open(savelist_t *s, const store_io_t *io)
{
    memset(s, 0, sizeof *s);
    if (!io) return false;
    s->io = io;

    /* List numbers in use anywhere, so a new list never matches a stale page. */
    uint32_t max = 0, list, idx;
    for (uint32_t p = 0; p < SAVE_NPAGES; p++)
        if (read_hdr(s, p, &list, &idx) && list != EMPTY && list > max) max = list;
    s->next_list = max + 1 == EMPTY ? 1 : max + 1;

    if (!read_hdr(s, 0, &list, &idx) || idx != 0) return true;
    s->have = true;
    s->list = list;
    uint32_t l1, i1;
    s->p1 = SAVE_NPAGES > 1 && read_hdr(s, 1, &l1, &i1) && l1 == list && i1 == 1;
    uint32_t slots = s->p1 ? SAVE_CAP : SAVE_PER_PAGE;   /* one page: the same */
    while (s->used < slots && !slot_empty(s, s->used)) {
        uint32_t m = rd(s, slot_addr(s->used) + 8);
        if (m >> 24 == META_TAG) s->live[s->count++] = (uint16_t)s->used;
        else if (m == META_DEL && s->count) s->count--;
        s->used++;
    }
    return true;
}

/* The next free slot, starting the list or its second page as needed.
 * Returns the slot, -1 when full, -2 if the flash refused. */
static int next_slot(savelist_t *s)
{
    if (!s->io) return -2;
    if (s->have && s->used >= SAVE_CAP) return -1;
    if (!s->have) {
        s->list = s->next_list;
        s->next_list = s->list + 1 == EMPTY ? 1 : s->list + 1;
        s->used = s->count = 0;
        s->p1 = false;
        if (write_hdr(s, 0)) return -2;
        s->have = true;
    }
    uint32_t k = s->used;
    if (k / SAVE_PER_PAGE == 1 && !s->p1) {
        if (write_hdr(s, 1)) return -2;
        s->p1 = true;
    }
    s->used++;                                      /* from here the slot is spent */
    return (int)k;
}

int save_add(savelist_t *s, float v, uint8_t fn, uint8_t tag, uint32_t time)
{
    int k = next_slot(s);
    if (k < 0) return k;
    uint32_t w;
    if (v != v) w = 0x7FC00000u;                    /* any NaN: never looks erased */
    else memcpy(&w, &v, 4);
    if (time == EMPTY) time = 0;
    uint32_t a = slot_addr((uint32_t)k);
    if (prog(s, a, w) || prog(s, a + 4, time)) return -2;
    if (prog(s, a + 8, (uint32_t)META_TAG << 24 | (uint32_t)tag << 8 | fn)) return -2;
    s->live[s->count] = (uint16_t)k;
    return (int)++s->count;
}

int save_delete_last(savelist_t *s)
{
    if (!s->io || !s->count) return -1;
    int k = next_slot(s);
    if (k < 0) return k;
    if (prog(s, slot_addr((uint32_t)k) + 8, META_DEL)) return -2;
    return (int)--s->count;
}

int save_clear(savelist_t *s)
{
    if (!s->io) return -2;
    s->have = s->p1 = false;
    s->used = s->count = 0;
    for (uint32_t p = 0; p < SAVE_NPAGES; p++)      /* page 0 first: the list is gone */
        if (erase(s, p)) return -2;
    return 0;
}

uint32_t save_count(const savelist_t *s) { return s->count; }

bool save_get(const savelist_t *s, uint32_t i, save_entry_t *e)
{
    if (!s->io || i >= s->count) return false;
    uint32_t a = slot_addr(s->live[i]), w = rd(s, a), m = rd(s, a + 8);
    memcpy(&e->value, &w, 4);
    e->time = rd(s, a + 4);
    e->fn = (uint8_t)(m & 0xFFu);
    e->tag = (uint8_t)(m >> 8 & 0xFFu);
    return true;
}
