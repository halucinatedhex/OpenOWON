/* The pieces of the OpenOWON Link firmware and how they talk.
 *
 * One task (link.c) owns both UARTs: it feeds the meter's bytes through
 * linkproto (records) and mux (replies, USB passthrough), or to the updater
 * while it owns the line, and runs every tick. The web server (web.c) and
 * Wi-Fi (wifi.c) post requests to it through link_post(); it broadcasts to
 * the pages through web_broadcast_*().
 */
#ifndef LINK_LINK_H
#define LINK_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "linkutil.h"
#include "ring.h"
#include "wsetup.h"

/* ---- link.c: the meter -------------------------------------------------- */

typedef enum { METER_NONE, METER_PROBING, METER_OURS, METER_STOCK } meter_kind_t;

typedef enum {
    REQ_CMD,          /* a SCPI line from a page (allowlisted), reply broadcast with id */
    REQ_QUERY,        /* a SCPI query for an HTTP handler: the reply lands in the query box (ticket) */
    REQ_INSTALL,      /* install: source in arg (0 uploaded, 1 stock), entry in arg2 (0 auto, 1 wire) */
    REQ_WIFI_STATUS,  /* re-send SYST:LINK:WIFI and the QR codes */
    REQ_TCP,          /* a SCPI line from the SCPI port (allowlisted): reply in the TCP box (ticket) */
} req_kind_t;

typedef struct {
    req_kind_t kind;
    int        id, arg, arg2;
    char       line[384];
    uint32_t   ticket;       /* REQ_QUERY */
} link_req_t;

void         link_start(void);
/* After Wi-Fi and the web server: the backlog gets the RAM that is left. */
void         link_alloc_backlog(void);
bool         link_post(const link_req_t *r);
/* A query for an HTTP handler: 0 if refused, else a ticket to poll with
 * link_query_result (1 done, 0 waiting, -1 lost or timed out). Nothing
 * points into the caller's stack, so giving up early is safe. */
uint32_t     link_query(const char *scpi);
int          link_query_result(uint32_t ticket, char *out, size_t cap);
/* An install running, or an installer on USB: no uploads, no installs, no OTA. */
bool         link_busy(void);
meter_kind_t link_meter(void);
const char  *link_idn(void);
const char  *link_state_raw(void);
const char  *link_settings_raw(void);
const char  *link_disp_json(void);
void         link_backlog(void (*send)(void *ctx, const uint8_t *frame, size_t n), void *ctx);
bool         link_usb_busy(void);
/* The SCPI port (tcp.c): a line from its client. 0 if refused (not on the
 * allowlist), else a ticket; *query says whether a reply will come, to poll
 * with link_tcp_result (1 done, 0 waiting, -1 refused or timed out: no
 * OpenOWON on the meter, an install running, or no answer). */
uint32_t     link_tcp_send(const char *line, bool *query);
int          link_tcp_result(uint32_t ticket, char *out, size_t cap);
/* The updater's progress, as JSON for the page. */
void         link_update_json(char *out, size_t cap);
void         link_set_reset_pin(void);

/* ---- wifi.c --------------------------------------------------------------- */

void        wifi_start(void);
void        wifi_page_active(void);
/* The last Wi-Fi events as JSON (/api/wifilog); returns the length. */
size_t      wifi_log_json(char *out, size_t cap);
/* Transmit power, 0.25 dBm: {"qdbm":saved,"now":in use,"trial":bool,
 * "trying":level to save or -1}. set tries the level (two joins) and saves
 * it only if both work (returns the clamped level, -1 if it can't start);
 * a trial joins the saved network n times at qdbm and goes back (false: not
 * connected, setup mode, a join or a trial already running). Setup mode
 * puts the saved level back to the default. */
void        wifi_txpower_json(char *out, size_t cap);
int         wifi_txpower_set(int qdbm);
bool        wifi_txtrial(int qdbm, int n);
/* Join a network from the setup page (async); result in wifi_json(). */
bool        wifi_join(const char *ssid, const char *pass, const char *name);
void        wifi_forget(const char *ssid);
void        wifi_order(int from, int to);
int         wifi_scan_json(char *out, size_t cap);
void        wifi_json(char *out, size_t cap);
void        wifi_setup_request(void);
void        wifi_radio(bool on);
/* For SYST:LINK:WIFI: state, ssid, node, ip, rssi, setup ssid, setup password. */
void        wifi_report(char *state, char *ssid, char *node, char *ip, int *rssi, char *ap_ssid, char *ap_pass);
const char *wifi_node(void);

/* ---- web.c ---------------------------------------------------------------- */

void web_start(void);

/* ---- tcp.c: SCPI over TCP, port LINK_SCPI_PORT, one client at a time ------ */

void tcp_start(void);
void web_broadcast_text(const char *json);
void web_broadcast_bin(const uint8_t *b, size_t n);

/* ---- store.c: NVS ---------------------------------------------------------- */

void store_init(void);
bool store_get_str(const char *key, char *out, size_t cap);
void store_set_str(const char *key, const char *v);
bool store_get_blob(const char *key, void *out, size_t len);
void store_set_blob(const char *key, const void *v, size_t len);

/* ---- update.c: the image partitions --------------------------------------- */

/* Write a received image (chunk by chunk); finish checks it. */
bool update_begin(int which, size_t total);       /* which: 0 uploaded image, 1 stock way back */
bool update_write(int which, const uint8_t *b, size_t n);
bool update_finish(int which, bool restore, char *why, size_t cap);
/* The stored image (mapped flash), or NULL. */
const uint8_t *update_image(int which, size_t *len, bool *restore);
bool update_way_back_ok(void);

#endif
