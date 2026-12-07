/* Every Utility setting by a stable name (B42), so a remote front end can
 * list, read and set them without knowing the menu. Over SCPI:
 *   SYST:SETT:LIST?        name|type|value|text|options;...  (one line)
 *   SYST:SETT? <name>      value,text
 *   SYST:SETT <name>,<v>   set; -222 out of range, -221 read-only
 * type: B bool, E enum (options: texts by index, '/'-separated), I int
 * (options: min/max/step), T read-only text, A action (any value runs it).
 * Values are what the setting stores: indexes for enums, the menu's units
 * for ints (0.1 V, 0.1 C, mOhm, Hz, ms, %). Texts are menu_value's.
 */
#ifndef APP_SETREG_H
#define APP_SETREG_H

#include <stddef.h>

#include "menu.h"

typedef enum { SR_BOOL, SR_ENUM, SR_INT, SR_TEXT, SR_ACTION } sr_type_t;

typedef struct {
    const char *name;
    menu_item_t item;
    sr_type_t   type;
    int         min, max, step;
} sr_def_t;

struct app;

int             setreg_count(void);
const sr_def_t *setreg_def(int i);
const sr_def_t *setreg_find(const char *name);
int             setreg_get(const struct app *a, const sr_def_t *d);
void            setreg_text(const struct app *a, const sr_def_t *d, char *out, size_t cap);
/* 0, or -222 (out of range), -221 (read-only). */
int             setreg_set(struct app *a, const sr_def_t *d, int v);
size_t          setreg_options(const struct app *a, const sr_def_t *d, char *out, size_t cap);

#endif
