/* See linkproto.h. */
#include "linkproto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void lp_init(lp_t *p, const lp_cb_t *cb)
{
    memset(p, 0, sizeof *p);
    p->cb = cb;
}

static bool parse_reading(char *t, lp_reading_t *r)
{
    /* seq,fn,range,flags,value[,sec] ; fn may hold a space ("VOLT AC") */
    char *f[6];
    int n = 0;
    for (char *s = t; n < 6; ) {
        f[n++] = s;
        char *c = strchr(s, ',');
        if (!c) break;
        *c = 0;
        s = c + 1;
    }
    if (n < 5) return false;
    char *end;
    memset(r, 0, sizeof *r);
    r->seq = (uint32_t)strtoul(f[0], &end, 10);
    if (*end || end == f[0]) return false;
    snprintf(r->fn, sizeof r->fn, "%s", f[1]);
    r->range = (int)strtol(f[2], &end, 10);
    if (*end || end == f[2]) return false;
    r->flags = (uint32_t)strtoul(f[3], &end, 16);
    if (*end || end == f[3]) return false;
    r->value = strtod(f[4], &end);
    if (*end || end == f[4]) return false;
    if (n == 6) {
        r->sec = strtod(f[5], &end);
        if (*end || end == f[5]) return false;
        r->has_sec = true;
    }
    return true;
}

static void record(lp_t *p)
{
    const lp_cb_t *cb = p->cb;
    if (p->rec_over || p->rn < 2 || p->rec[1] != ',') { p->bad++; return; }
    p->rec[p->rn] = 0;
    char *body = p->rec + 2;
    switch (p->rec[0]) {
    case 'R': {
        lp_reading_t r;
        if (!parse_reading(body, &r)) { p->bad++; return; }
        if (cb->reading) cb->reading(cb->ctx, &r);
        break;
    }
    case 'D': {
        const char *f[4] = { "", "", "", "" };
        char *s = body;
        for (int i = 0; i < 4 && s; i++) {
            f[i] = s;
            char *c = strchr(s, ',');
            if (c) { *c = 0; s = c + 1; } else s = NULL;
        }
        if (cb->display) cb->display(cb->ctx, f);
        break;
    }
    case 'S':
        if (cb->state) cb->state(cb->ctx, body);
        break;
    default:
        p->bad++;
        break;
    }
}

void lp_feed(lp_t *p, const uint8_t *b, size_t n)
{
    const lp_cb_t *cb = p->cb;
    size_t run = 0;                       /* start of the pending pass-through run */
    for (size_t i = 0; i < n; i++) {
        uint8_t c = b[i];
        if (p->in_rec) {
            if (c == '\n') {
                record(p);
                p->in_rec = false;
                run = i + 1;
            } else if (c != '\r') {
                if (p->rn < LP_REC_MAX - 1) p->rec[p->rn++] = (char)c;
                else p->rec_over = true;
            }
            continue;
        }
        if (c == LP_RS) {
            if (i > run && cb->pass) cb->pass(cb->ctx, b + run, i - run);
            p->in_rec = true;
            p->rec_over = false;
            p->rn = 0;
            continue;
        }
        if (c == '\n') {
            if (p->ln && p->line[p->ln - 1] == '\r') p->ln--;
            p->line[p->ln] = 0;
            if (cb->line) cb->line(cb->ctx, p->line);
            p->ln = 0;
        } else if (p->ln < LP_LINE_MAX - 1) {
            p->line[p->ln++] = (char)c;
        }
    }
    if (!p->in_rec && n > run && cb->pass) cb->pass(cb->ctx, b + run, n - run);
}
