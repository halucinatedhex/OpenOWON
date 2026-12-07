/* One meter UART, two clients: the USB side (the CH340, whatever the PC
 * runs) and the ESP32 itself (the web page's commands).
 *
 * USB traffic is never held back or changed. Each line sent to the meter
 * adds one expected reply per query in it (a '?' outside quotes) to a FIFO
 * of owners; the meter answers in order, so each reply line goes to its
 * owner: the USB side, or the ESP32's reply callback. The ESP32 sends a
 * command only when nothing is outstanding, the USB side has no partial
 * line and has been quiet for MUX_USB_QUIET_MS.
 *
 * The ESP32's own queries are MUX_MARKED: ";SYST:LINK:MARK? <id>" goes on
 * the end and every line up to "MARK <id>" is its reply, however many lines
 * (or none, for a query the meter doesn't answer). A timed-out marked
 * reply is still swallowed when it comes, never passed to USB. MUX_LINE
 * (one line, for the probe of an unknown meter) and USB queries expire;
 * every byte for the oldest owner pushes its deadline back, an ESP32
 * query's only up to MUX_C3_MAX_MS after it was sent, and a late one's not
 * at all: OpenOWON's once-a-second status line kept an unanswered query
 * alive for good, the ESP32 silent and USB deaf (bench, 2026-12-07).
 *
 * Raw mode: when the USB side sends `start` (an installer), everything
 * passes both ways untouched and the ESP32 stays silent, until the USB side
 * has been quiet for MUX_RAW_QUIET_MS. Only the installer holds it: after an
 * install OpenOWON prints a status line every second, and counting the
 * meter's bytes kept raw mode on for good (bench, 2026-12-06). The longest
 * installer silence is the bootloader's erase, ~2.7 s.
 *
 * The meter's bytes come in through mux_from_meter: in normal mode only
 * the ones linkproto passes (records already taken out); in raw mode
 * (mux_raw) all of them, without linkproto.
 */
#ifndef MUX_H
#define MUX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MUX_Q              8
#define MUX_CMD_MAX      384
#define MUX_PEND          16
#define MUX_REPLY_MAX   4096
#define MUX_USB_QUIET_MS  20u
#define MUX_C3_TIMEOUT_MS 1000u
#define MUX_USB_TIMEOUT_MS 2000u
#define MUX_RAW_QUIET_MS  5000u
#define MUX_LATE_MS       5000u     /* how long a timed-out marked reply is still swallowed */
#define MUX_C3_MAX_MS     4000u     /* an ESP32 query's longest life, however chatty the meter */

#define MUX_NOREPLY 0               /* mux_send modes */
#define MUX_LINE    1
#define MUX_MARKED  2

typedef struct {
    void *ctx;
    void (*to_meter)(void *ctx, const uint8_t *b, size_t n);
    void (*to_usb)(void *ctx, const uint8_t *b, size_t n);
    /* A reply to mux_send's command `id`; line NULL and timeout true if none came. */
    void (*reply)(void *ctx, int id, const char *line, bool timeout);
    uint32_t (*now_ms)(void *ctx);
} mux_io_t;

typedef struct { int id; char cmd[MUX_CMD_MAX]; int mode; } mux_cmd_t;
/* owner: -1 USB, else a command id; marked: ends at MARK <owner>; late: timed out, swallowing */
typedef struct { int owner; uint32_t deadline, born; bool marked, late; } mux_pend_t;

typedef struct {
    const mux_io_t *io;
    /* outstanding replies, oldest first */
    mux_pend_t pend[MUX_PEND];
    int        npend;
    /* the USB side */
    bool     usb_partial;          /* bytes of a line sent, no end yet */
    bool     usb_quote;
    int      usb_queries;          /* in the partial line */
    uint32_t usb_last;
    uint8_t  start_match;          /* bytes of `start` matched so far (across reads) */
    /* the meter's reply to the ESP32, being collected */
    char     reply[MUX_REPLY_MAX];
    size_t   rn, mark_at;              /* mark_at: where the current line began */
    /* the ESP32's queue */
    mux_cmd_t q[MUX_Q];
    int      qn, next_id;
    bool     raw, hold;
    uint32_t raw_last;
} mux_t;

void mux_init(mux_t *m, const mux_io_t *io);
void mux_from_usb(mux_t *m, const uint8_t *b, size_t n);
void mux_from_meter(mux_t *m, const uint8_t *b, size_t n);
/* Queue a command (no line end); mode MUX_NOREPLY, MUX_LINE or MUX_MARKED.
 * Returns its id, or -1 when the queue is full or the line too long. */
int  mux_send(mux_t *m, const char *cmd, int mode);
void mux_tick(mux_t *m);
bool mux_raw(const mux_t *m);
/* Held: the updater owns the meter's UART. USB bytes are dropped, the
 * queue waits, nothing is forwarded. */
void mux_hold(mux_t *m, bool on);

#endif
