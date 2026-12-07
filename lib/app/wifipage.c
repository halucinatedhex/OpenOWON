/* See wifipage.h. */
#include "wifipage.h"

#include <stdio.h>
#include <string.h>

#include "app.h"

/* Not time-critical: size over speed (the meter build is -O2, and the image
 * must fit 18 bootloader packs; linker/app.ld). */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("Os")
#endif
/* Base64 (RFC 4648), as the ESP32 sends the modules. */
static int b64v(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int wifi_qr_set(app_t *a, int slot, int size, const char *s)
{
    if (slot < 0 || slot > 1 || size < 21 || size > WIFI_QR_MAX || (size - 21) % 4) return -224;
    size_t need = ((size_t)size * (size_t)size + 7) / 8, n = 0;
    uint8_t out[WIFI_QR_BYTES];
    uint32_t acc = 0;
    int bits = 0;
    for (; *s && *s != '='; s++) {
        int v = b64v(*s);
        if (v < 0) return -224;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= sizeof out) return -224;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    if (n != need) return -224;
    memcpy(a->wifi_qr[slot], out, need);
    a->wifi_qr_size[slot] = (uint8_t)size;
    a->dirty = true;
    return 0;
}

#define LINE(...) snprintf(v->wifi_line[v->wifi_nlines++], sizeof v->wifi_line[0], __VA_ARGS__)

void wifi_page_view(app_t *a)
{
    app_view_t *v = &a->view;
    const link_wifi_t *w = &a->wifi;
    v->wifi_nlines = 0;
    if (!a->wifi_on) {
        LINE("Wi-Fi is OFF");
        LINE("Utility -> WI-FI turns it on");
    } else if (!w->state[0]) {
        LINE("Wi-Fi: no ESP32 link reported");
        LINE("(the front end isn't fitted or");
        LINE(" hasn't started yet)");
    } else if (strcmp(w->state, "setup") == 0) {
        const char *ip = w->ip[0] ? w->ip : "192.168.4.1";
        LINE("Setup: join this network");
        LINE("%s", w->ap_ssid);
        LINE("Password: %s", w->ap_pass);
        LINE("then open http://%s", ip);
        v->wifi_qr = a->wifi_qr_size[0] && a->wifi_qr_size[1];
        if (v->wifi_qr) LINE("Scan: left joins, right opens");
    } else {
        LINE("Wi-Fi: %s", w->state);
        if (w->ssid[0]) LINE("Network: %s", w->ssid);
        if (w->node[0]) LINE("Address: http://%s.local", w->node);
        if (w->ip[0]) LINE("IP: %s", w->ip);
        if (w->rssi) LINE("Signal: %d dBm", w->rssi);
        LINE("F1 SETUP: change network");
    }
    snprintf(v->key_label[0], sizeof v->key_label[0], "SETUP");
    snprintf(v->key_label[4], sizeof v->key_label[4], "EXIT");
}

bool wifi_page_key(app_t *a, app_key_t k)
{
    a->dirty = true;
    switch (k) {
    case KEY_F1:
        a->wifi_setup_req++;          /* the ESP32 sees setup= change in the state */
        return true;
    case KEY_LEFT: case KEY_F5: case KEY_UTILITY: case KEY_RUNSTOP:   /* back to the menu */
        a->wifi_page = false;
        a->hash_valid = false;
        return true;
    default:
        return true;
    }
}
