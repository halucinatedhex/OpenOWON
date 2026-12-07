/* See mux.h. */
#include "mux.h"

#include <stdio.h>
#include <string.h>

void mux_init(mux_t *m, const mux_io_t *io)
{
    memset(m, 0, sizeof *m);
    m->io = io;
    m->next_id = 1;
}

static uint32_t now(const mux_t *m) { return m->io->now_ms(m->io->ctx); }

static void push_pend(mux_t *m, int owner, uint32_t timeout, bool marked)
{
    if (m->npend == MUX_PEND) {               /* full: the oldest is surely lost */
        memmove(m->pend, m->pend + 1, sizeof m->pend[0] * (MUX_PEND - 1));
        m->npend--;
    }
    m->pend[m->npend].owner = owner;
    m->pend[m->npend].deadline = now(m) + timeout;
    m->pend[m->npend].born = now(m);
    m->pend[m->npend].marked = marked;
    m->pend[m->npend].late = false;
    m->npend++;
}

static void pop_pend(mux_t *m)
{
    if (!m->npend) return;
    memmove(m->pend, m->pend + 1, sizeof m->pend[0] * (size_t)(m->npend - 1));
    m->npend--;
    m->rn = 0;
    m->mark_at = 0;
}

static void enter_raw(mux_t *m)
{
    m->raw = true;
    m->raw_last = now(m);
    m->npend = 0;
    m->rn = 0;
    m->usb_partial = false;
}

void mux_from_usb(mux_t *m, const uint8_t *b, size_t n)
{
    if (m->hold || !n) return;
    m->usb_last = now(m);
    if (!m->raw) {
        /* `start` (possibly split across reads): an installer. `start` has
         * no repeated prefix, so on a mismatch only 's' restarts. */
        bool start = false;
        for (size_t i = 0; i < n && !start; i++) {
            if (b[i] == (uint8_t)"start"[m->start_match]) start = ++m->start_match == 5;
            else m->start_match = b[i] == 's';
        }
        if (start) enter_raw(m);
    }
    if (m->raw) {
        m->raw_last = now(m);
        m->io->to_meter(m->io->ctx, b, n);
        return;
    }
    for (size_t i = 0; i < n; i++) {
        char c = (char)b[i];
        if (c == '"') m->usb_quote = !m->usb_quote;
        else if (c == '?' && !m->usb_quote) m->usb_queries++;
        if (c == '\n' || c == '\r') {
            for (int q = 0; q < m->usb_queries; q++) push_pend(m, -1, MUX_USB_TIMEOUT_MS, false);
            m->usb_queries = 0;
            m->usb_quote = false;
            m->usb_partial = false;
        } else {
            m->usb_partial = true;
        }
    }
    m->io->to_meter(m->io->ctx, b, n);
}

/* The oldest owner's reply line is complete (in m->reply for the ESP32). */
static void line_done(mux_t *m)
{
    mux_pend_t *p = &m->pend[0];
    if (p->owner < 0) { pop_pend(m); return; }
    m->reply[m->rn] = 0;
    if (m->rn && m->reply[m->rn - 1] == '\r') m->reply[--m->rn] = 0;
    if (!p->marked) {                             /* one line */
        int id = p->owner;
        bool late = p->late;
        pop_pend(m);
        if (!late) m->io->reply(m->io->ctx, id, m->reply, false);
        return;
    }
    /* marked: collect lines up to MARK <id> */
    char mark[24];
    int k = snprintf(mark, sizeof mark, "MARK %d", p->owner);
    size_t start = m->mark_at;                    /* where this line began */
    if (m->rn - start == (size_t)k && !memcmp(m->reply + start, mark, (size_t)k)) {
        if (start) start--;                       /* the '\n' before the mark */
        m->reply[start] = 0;
        int id = p->owner;
        bool late = p->late;
        pop_pend(m);
        if (!late) m->io->reply(m->io->ctx, id, m->reply, false);
        return;
    }
    if (m->rn < MUX_REPLY_MAX - 1) m->reply[m->rn++] = '\n';
    m->mark_at = m->rn;
}

void mux_from_meter(mux_t *m, const uint8_t *b, size_t n)
{
    if (m->hold || !n) return;
    if (m->raw) {          /* the meter's bytes don't hold raw mode: a running OpenOWON
                              prints a line a second (bench, 2026-12-06) */
        m->io->to_usb(m->io->ctx, b, n);
        return;
    }
    size_t run = 0;
    for (size_t i = 0; i < n; i++) {
        if (m->npend && !m->pend[0].late) {       /* it's coming: keep its owner */
            mux_pend_t *p = &m->pend[0];
            uint32_t d = now(m) + (p->owner < 0 ? MUX_USB_TIMEOUT_MS : MUX_C3_TIMEOUT_MS);
            uint32_t cap = p->born + MUX_C3_MAX_MS;
            if (p->owner >= 0 && (int32_t)(d - cap) > 0) d = cap;
            p->deadline = d;
        }
        bool c3 = m->npend && m->pend[0].owner >= 0;
        if (!c3) {
            if (b[i] == '\n') {                  /* a USB reply (or nobody's) ends */
                m->io->to_usb(m->io->ctx, b + run, i + 1 - run);
                run = i + 1;
                if (m->npend) pop_pend(m);
            }
            continue;
        }
        /* the ESP32's reply: collect, never forward */
        if (i > run) m->io->to_usb(m->io->ctx, b + run, i - run);
        if (b[i] == '\n') line_done(m);
        else if (m->rn < MUX_REPLY_MAX - 1) m->reply[m->rn++] = (char)b[i];
        run = i + 1;
    }
    if (n > run) m->io->to_usb(m->io->ctx, b + run, n - run);
}

int mux_send(mux_t *m, const char *cmd, int mode)
{
    if (m->qn == MUX_Q || strlen(cmd) >= MUX_CMD_MAX - 32) return -1;
    mux_cmd_t *c = &m->q[m->qn++];
    c->id = m->next_id++;
    if (m->next_id <= 0 || m->next_id > 99999999) m->next_id = 1;
    if (mode == MUX_MARKED) snprintf(c->cmd, sizeof c->cmd, "%s;SYST:LINK:MARK? %d", cmd, c->id);
    else snprintf(c->cmd, sizeof c->cmd, "%s", cmd);
    c->mode = mode;
    mux_tick(m);
    return c->id;
}

void mux_tick(mux_t *m)
{
    uint32_t t = now(m);
    if (m->raw && t - m->raw_last >= MUX_RAW_QUIET_MS) {
        m->raw = false;
        m->start_match = 0;
    }
    /* expire unanswered replies, oldest first; a marked one is reported
     * but kept a while, so its late lines are swallowed, not sent to USB */
    while (m->npend && (int32_t)(t - m->pend[0].deadline) >= 0) {
        mux_pend_t *p = &m->pend[0];
        if (p->owner >= 0 && !p->late) m->io->reply(m->io->ctx, p->owner, NULL, true);
        if (p->marked && !p->late) {
            p->late = true;
            p->deadline = t + MUX_LATE_MS;
            break;
        }
        pop_pend(m);
    }
    if (m->raw || m->hold || !m->qn || m->npend || m->usb_partial) return;
    if (t - m->usb_last < MUX_USB_QUIET_MS) return;
    mux_cmd_t c = m->q[0];
    memmove(m->q, m->q + 1, sizeof m->q[0] * (size_t)(m->qn - 1));
    m->qn--;
    size_t len = strlen(c.cmd);
    c.cmd[len] = '\n';
    m->io->to_meter(m->io->ctx, (const uint8_t *)c.cmd, len + 1);
    if (c.mode != MUX_NOREPLY) push_pend(m, c.id, MUX_C3_TIMEOUT_MS, c.mode == MUX_MARKED);
}

bool mux_raw(const mux_t *m) { return m->raw; }

void mux_hold(mux_t *m, bool on)
{
    m->hold = on;
    m->npend = 0;
    m->rn = 0;
    m->usb_partial = false;
    m->raw = false;
}
