/* The meter's link stream, as the ESP32 reads it (docs/scpi.md, "Link mode").
 *
 * Bytes from the meter are split, byte-exact, into records (from RS, 0x1E,
 * to the newline) and everything else. Everything else goes to `pass` in
 * order (it is what the USB side would have seen without us) and, line by
 * line with CR stripped, to `line` (for matching replies to commands).
 * Records are parsed and handed to `reading`, `display` and `state`.
 * Portable C: no ESP-IDF, host-tested (test/test_link_proto).
 */
#ifndef LINKPROTO_H
#define LINKPROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LP_RS        0x1e
#define LP_REC_MAX   256
#define LP_LINE_MAX  4096       /* SYST:SETT:LIST? is one long line */

typedef struct {
    uint32_t seq;
    char     fn[12];
    int      range;
    uint32_t flags;
    double   value, sec;
    bool     has_sec;
} lp_reading_t;

typedef struct {
    void *ctx;
    void (*reading)(void *ctx, const lp_reading_t *r);
    void (*display)(void *ctx, const char *const f[4]);   /* reading, unit, range, status */
    void (*state)(void *ctx, const char *text);
    void (*pass)(void *ctx, const uint8_t *b, size_t n);
    void (*line)(void *ctx, const char *line);
} lp_cb_t;

typedef struct {
    const lp_cb_t *cb;
    bool     in_rec, rec_over;
    char     rec[LP_REC_MAX];
    size_t   rn;
    char     line[LP_LINE_MAX];
    size_t   ln;
    uint32_t bad;               /* records dropped: too long or malformed */
} lp_t;

void lp_init(lp_t *p, const lp_cb_t *cb);
void lp_feed(lp_t *p, const uint8_t *b, size_t n);

#endif
