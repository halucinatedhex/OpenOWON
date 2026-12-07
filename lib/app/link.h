/* Link mode (B42): the stream an ESP32 front end inside the meter reads.
 *
 * Claimed with SYST:LINK ON; never on at power-on, so USB tools see nothing
 * new unless something asks for it. While claimed, the meter sends framed
 * records between its ordinary replies, each starting with ASCII RS (0x1E)
 * and ending with "\r\n":
 *   R,<seq>,<fn>,<range>,<flags hex>,<value %.7E>[,<secondary %.7E>]
 *       one per conversion (flags: 1 over, 2 hunting, 4 hold, 8 REL, 16 auto)
 *   D,<reading>,<unit>,<range>,<status>
 *       the display's text, when it changes
 *   S,<state>   the state (link_state_text), when it changes
 * The link UART runs at 115200 while claimed; the BAUD setting is then the
 * ESP32's to apply on the USB side (it reads baud= from the state).
 */
#ifndef APP_LINK_H
#define APP_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "acquire.h"

#define LINK_RS       '\x1e'
#define LINK_BAUD     115200u
#define LINK_F_OVER   0x01u
#define LINK_F_HUNT   0x02u
#define LINK_F_HOLD   0x04u
#define LINK_F_REL    0x08u
#define LINK_F_AUTO   0x10u

/* What the ESP32 reports about Wi-Fi (SYST:LINK:WIFI), for Utility -> WI-FI. */
typedef struct {
    char   state[12];        /* off, connecting, connected, setup */
    char   ssid[33];
    char   node[25];
    char   ip[16];
    char   ap_ssid[33];      /* the setup network, in setup mode */
    char   ap_pass[17];
    int8_t rssi;
} link_wifi_t;

struct app;

void   link_claim(struct app *a, bool on);
void   link_sample(struct app *a, const acq_sample_t *s);   /* every primary conversion */
void   link_display(struct app *a);                          /* after the view is built */
void   link_step(struct app *a);                             /* every app_step */
size_t link_state_text(const struct app *a, char *out, size_t cap);

#endif
