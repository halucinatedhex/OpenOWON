/* Saved readings (forum #329/#331): a list of single readings, each with
 * its own function and unit, saved by hand and kept through power cuts.
 * Stock keeps a function and range for every point of its log and shows a
 * list; OpenOWON's recording (lib/datalog) holds one quantity, so this is a
 * separate list beside it.
 *
 * It lives in the one free page 0x0803C800-0x0803CFFF, above our settings
 * (lib/store, 0x0803B800-0x0803C7FF). The page above it, 0x0803D000, is
 * OWON's bootloader's state page (docs/bootloader.md): never ours.
 *
 * Layout: the 2 KB page starts with a 16-byte header, then 12-byte entries.
 *
 *   header word 0  list number
 *          word 1  page index (0 or 1)
 *          word 2  reserved (erased)
 *          word 3  magic "XDSV", programmed last
 *
 *   entry  word 0  value, IEEE float32 (NaN stored as 0x7FC00000, overload +Inf)
 *          word 1  time, Unix seconds (0 = the clock wasn't set)
 *          word 2  meta, programmed last: 0x5A in bits 24-31, the unit tag in
 *                  8-15, the function in 0-7
 *   delete marker: words 0-1 erased, word 2 = 0xD1000000: the newest entry
 *                  before it is deleted
 *
 * Slots are appended and never rewritten (the FMC refuses to program a word
 * that isn't erased), so a delete is a marker in the next slot: it takes a
 * slot, and a full list can only be cleared. A slot with any word written is
 * used; it is an entry only once its meta word is, so a power cut never
 * leaves a torn entry. The code allows more pages (a page n belongs to
 * the list only if its header carries the list's number and index n), but
 * there is one: every update erases it with the rest of 0x08002800-0x0803CFFF.
 *
 * Every flash access goes through store_io_t, and addresses outside the page
 * are refused here, independently of the HAL.
 */
#ifndef SAVELIST_H
#define SAVELIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "store.h"

#define SAVE_BASE      0x0803C800u
#define SAVE_END       0x0803D000u          /* OWON's bootloader state page starts here: never reached */
#define SAVE_PAGE      2048u
#define SAVE_NPAGES    1u
#define SAVE_HDR       16u
#define SAVE_ENTRY     12u
#define SAVE_PER_PAGE  ((SAVE_PAGE - SAVE_HDR) / SAVE_ENTRY)    /* 169 */
#define SAVE_CAP       (SAVE_PER_PAGE * SAVE_NPAGES)             /* 169 */
#define SAVE_MAGIC     0x56534458u          /* "XDSV" */

typedef struct {
    float    value;
    uint32_t time;          /* Unix seconds, 0 if the clock wasn't set */
    uint8_t  fn, tag;       /* meas_fn_t and the app's unit tag (app_rec_tag) */
} save_entry_t;

typedef struct {
    const store_io_t *io;
    bool     have;          /* page 0 holds the list's header */
    bool     p1;            /* page 1 belongs to the list (only with SAVE_NPAGES 2) */
    uint32_t list;
    uint32_t next_list;
    uint32_t used;          /* slots used, markers and deleted entries included */
    uint32_t count;         /* entries */
    uint16_t live[SAVE_CAP];  /* slot of each entry, oldest first */
} savelist_t;

/* Scan the two pages. Never writes. False without io. */
bool     save_open(savelist_t *s, const store_io_t *io);
/* Append an entry. Returns the new count, -1 when full, -2 if the flash
 * refused (what was written before stays). */
int      save_add(savelist_t *s, float v, uint8_t fn, uint8_t tag, uint32_t time);
/* Delete the newest entry. Returns the new count, -1 if there is none or
 * no slot is left for the marker, -2 if the flash refused. */
int      save_delete_last(savelist_t *s);
/* Erase the list. Returns 0, or -2. */
int      save_clear(savelist_t *s);
uint32_t save_count(const savelist_t *s);
/* Entry i, oldest first. */
bool     save_get(const savelist_t *s, uint32_t i, save_entry_t *e);

#endif
