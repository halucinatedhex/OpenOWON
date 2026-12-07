/* See link.h. */
#include "link.h"

#include <stdio.h>
#include <string.h>

#include "app.h"
#include "readout.h"

/* Not time-critical: size over speed (the meter build is -O2, and the image
 * must fit 18 bootloader packs; linker/app.ld). */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("Os")
#endif

#define LINK_STATE_EVERY_MS 50u
#define LINK_KEEPALIVE_MS 2000u   /* an S record at least this often: the ESP32 knows we are here */

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

static void out(const app_t *a, const char *s, size_t n)
{
    if (a->p->serial_write) a->p->serial_write(s, n);
}

void link_claim(app_t *a, bool on)
{
    a->link = on;                     /* not link_seen: the installer's Live view claims too */
    a->link_state_hash = 0;           /* send the state and display at once */
    a->link_view_hash = 0;
    a->link_state_at = a->p->millis() - LINK_STATE_EVERY_MS;
    app_apply_prefs(a);               /* 115200 while claimed */
}

void link_sample(app_t *a, const acq_sample_t *s)
{
    if (s->secondary) { a->link_sec = s->value; a->link_have_sec = true; return; }
    if (!a->link) return;
    unsigned flags = 0;
    if (s->overrange || readout_overload(a->fn, a->range[a->fn], s->value)) flags |= LINK_F_OVER;
    if (a->hunting) flags |= LINK_F_HUNT;
    if (a->hold) flags |= LINK_F_HOLD;
    if (a->rel) flags |= LINK_F_REL;
    if (a->autorange) flags |= LINK_F_AUTO;
    char b[96];
    int n = snprintf(b, sizeof b, "%cR,%lu,%s,%d,%x,%.7E", LINK_RS, (unsigned long)a->link_seq++,
                     app_scpi_fn_name(a->fn), a->range[a->fn], flags, s->value);
    if (a->dual && a->link_have_sec && n > 0 && (size_t)n < sizeof b)
        n += snprintf(b + n, sizeof b - (size_t)n, ",%.7E", a->link_sec);
    if (n > 0 && (size_t)n < sizeof b - 2) { b[n++] = '\r'; b[n++] = '\n'; out(a, b, (size_t)n); }
}

/* Commas inside a field would split it on the far side. */
static void field(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    for (; src[i] && i + 1 < cap; i++) dst[i] = src[i] == ',' ? ';' : src[i];
    dst[i] = 0;
}

void link_display(app_t *a)
{
    if (!a->link) return;
    const app_view_t *v = &a->view;
    char r[24], u[16], g[32], st[48], b[160];
    field(r, sizeof r, v->reading);
    field(u, sizeof u, v->unit);
    field(g, sizeof g, v->range);
    field(st, sizeof st, v->status);
    int n = snprintf(b, sizeof b, "%cD,%s,%s,%s,%s\r\n", LINK_RS, r, u, g, st);
    if (n <= 0 || (size_t)n >= sizeof b) return;
    uint32_t h = fnv(2166136261u, b, (size_t)n) | 1u;
    if (h == a->link_view_hash) return;
    a->link_view_hash = h;
    out(a, b, (size_t)n);
}

size_t link_state_text(const app_t *a, char *o, size_t cap)
{
    static const char *const rate[] = { "S", "M", "F" };
    static const char *const math[] = { "OFF", "STATS", "DBM" };
    uint8_t set[SETTINGS_MAX_LEN];
    size_t sn = settings_pack(a, set, sizeof set);
    const char *mth = a->math == MATH_DBM && a->db_mode ? "DB" : math[a->math % 3];
    const char *dual = !a->dual ? "NONE" : a->power ? "POW" : app_scpi_fn_name(a->dual_fn);
    int n = snprintf(o, cap, "fn=%s;range=%d;auto=%d;rate=%s;hold=%d;rel=%d;math=%s;dual=%s;power=%d;"
                     "rec=%d;baud=%lu;wifi=%u;setup=%u;cfg=%08lx",
                     app_scpi_fn_name(a->fn), a->range[a->fn], a->autorange, rate[a->rate % 3],
                     a->hold, a->rel, mth, dual, a->power, a->log.active,
                     (unsigned long)menu_baud[a->baud_idx], a->wifi_on, a->wifi_setup_req,
                     (unsigned long)fnv(2166136261u, set, sn));
    return n > 0 ? (size_t)n : 0;
}

void link_step(app_t *a)
{
    if (!a->link) return;
    uint32_t now = a->p->millis();
    if (now - a->link_state_at < LINK_STATE_EVERY_MS) return;
    a->link_state_at = now;
    char t[200], b[208];
    link_state_text(a, t, sizeof t);
    uint32_t h = fnv(2166136261u, t, strlen(t)) | 1u;
    if (h == a->link_state_hash && now - a->link_state_sent < LINK_KEEPALIVE_MS) return;
    a->link_state_hash = h;
    a->link_state_sent = now;
    int n = snprintf(b, sizeof b, "%cS,%s\r\n", LINK_RS, t);
    if (n > 0 && (size_t)n < sizeof b) out(a, b, (size_t)n);
}
