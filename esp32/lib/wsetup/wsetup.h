/* Wi-Fi setup for the OpenOWON Link (design: "Wi-Fi setup").
 *
 * Names: the node name becomes <name>.local and the setup network
 * OpenOWON-Setup-<name>; the setup network's password is WS_AP_PASS, the
 * same on every Link, shown on the meter's screen with a join QR code. QR
 * codes for the meter's Wi-Fi page are encoded here (the meter has no room
 * for an encoder) and sent as SYST:LINK:QR.
 *
 * The fallback machine: at power-on, if no saved network connects within
 * 20 s, setup mode starts; a dropped connection gets 120 s; setup mode
 * keeps retrying the saved networks every 30 s and closes itself when one
 * connects, unless someone has used the setup page in the last 60 s.
 * Every function returns WS_A_* actions for the glue to carry out.
 * Portable C, host-tested (test/test_link_wsetup).
 */
#ifndef WSETUP_H
#define WSETUP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WS_NAME_MAX      24
#define WS_NNETS          5
#define WS_AP_PASS       "openowon"   /* the setup network's password: fixed, simple (owner, 2026-12-08) */
#define WS_AP_PASS_LEN   8
#define WS_QR_MAX        41      /* version 6: the meter's limit */
#define WS_QR_BYTES      ((WS_QR_MAX * WS_QR_MAX + 7) / 8)
#define WS_QR_CMD_MAX   320      /* the meter's SCPI line */
#define WS_BOOT_MS     20000u
#define WS_DROP_MS    120000u
#define WS_RETRY_MS    30000u
#define WS_QUICK_RETRY_MS 3000u   /* after an attempt fails while connecting */
#define WS_PAGE_IDLE_MS 60000u

#define WS_A_START_AP  1u
#define WS_A_STOP_AP   2u
#define WS_A_TRY_STA   4u
#define WS_A_STOP_STA  8u

bool   ws_node_name_ok(const char *n);                        /* [a-z0-9-]{1,24}, no '-' at either end */
void   ws_default_name(char out[WS_NAME_MAX + 1], const uint8_t mac[6]);
void   ws_ap_ssid(char out[33], const char *node);
/* WIFI:T:WPA;S:<ssid>;P:<pass>;; with \ ; , : " escaped; T:nopass without a password. */
size_t ws_qr_text(char *out, size_t cap, const char *ssid, const char *pass);
/* QR modules of text, bit y*size+x (LSB first); returns the size, 0 if too long. */
int    ws_qr_bits(const char *text, uint8_t bits[WS_QR_BYTES]);
void   ws_base64(const uint8_t *b, size_t n, char *out);       /* out: 4*ceil(n/3)+1 */
/* SYST:LINK:QR <slot>,<size>,"<base64>"; returns the length, 0 if it doesn't fit. */
size_t ws_qr_command(char *out, size_t cap, int slot, const uint8_t *bits, int size);

typedef struct { char ssid[33], pass[65]; } ws_net_t;
typedef struct { ws_net_t n[WS_NNETS]; uint8_t count; } ws_list_t;
typedef struct { char ssid[33]; int rssi; } ws_seen_t;

int  ws_list_add(ws_list_t *l, const char *ssid, const char *pass);   /* to the front; 0 or -1 */
void ws_list_forget(ws_list_t *l, const char *ssid);
void ws_list_move(ws_list_t *l, int from, int to);
int  ws_pick(const ws_list_t *l, const ws_seen_t *seen, int nseen);    /* list index, -1 none */

typedef enum { WS_OFF, WS_CONNECTING, WS_CONNECTED, WS_SETUP } ws_mode_t;

typedef struct {
    ws_mode_t mode;
    bool      ap, sta_up, have_saved, page_seen, quick;
    uint32_t  since, timeout, last_try, page_at, quick_at;
} ws_fsm_t;

unsigned ws_init(ws_fsm_t *f, bool wifi_on, bool have_saved, uint32_t now);
unsigned ws_tick(ws_fsm_t *f, uint32_t now);
unsigned ws_ev_connected(ws_fsm_t *f, uint32_t now);
unsigned ws_ev_disconnected(ws_fsm_t *f, uint32_t now);
unsigned ws_ev_setup_request(ws_fsm_t *f, uint32_t now);
void     ws_ev_page_active(ws_fsm_t *f, uint32_t now);
unsigned ws_ev_wifi_on(ws_fsm_t *f, bool on, uint32_t now);
/* A join from the setup page starts: the current station is dropped for it. */
void     ws_join_start(ws_fsm_t *f, uint32_t now);
/* A join tried from the setup page: saved (to the front) only if it worked.
 * If it failed: setup mode stays as it is; otherwise the saved networks are
 * tried again, and setup mode follows if none connects (WS_BOOT_MS). */
unsigned ws_join_result(ws_fsm_t *f, ws_list_t *l, const char *ssid, const char *pass, bool ok,
                        uint32_t now);

#endif
