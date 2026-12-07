/* Utility -> WI-FI SETUP (B42): the ESP32 front end's Wi-Fi as it reports
 * it (SYST:LINK:WIFI). In setup mode the page shows the setup network's
 * name and password and two QR codes: one joins that network (the standard
 * WIFI: format phone cameras read), one opens the setup page. The ESP32
 * encodes both and sends the modules (SYST:LINK:QR): an encoder is ~9 KB,
 * more than the meter's flash has left. F1 asks the
 * ESP32 for setup mode (the state's setup= counter); F5 goes back.
 */
#ifndef APP_WIFIPAGE_H
#define APP_WIFIPAGE_H

#include <stdbool.h>
#include <stddef.h>

#include "platform.h"

struct app;

#define WIFI_QR_MAX   41         /* modules a side: QR version 6 at most */
#define WIFI_QR_BYTES ((WIFI_QR_MAX * WIFI_QR_MAX + 7) / 8)
#define WIFI_NLINES    6

/* SYST:LINK:QR <slot>,<size>,"<base64>": a QR code the ESP32 encoded (slot
 * 0 joins the setup network, 1 opens the page). Returns 0, or -224. */
int  wifi_qr_set(struct app *a, int slot, int size, const char *b64);

void wifi_page_view(struct app *a);                 /* lines, QR codes, keys */
bool wifi_page_key(struct app *a, app_key_t k);      /* true: handled */

#endif
