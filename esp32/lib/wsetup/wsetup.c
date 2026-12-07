/* See wsetup.h. */
#include "wsetup.h"

#include <stdio.h>
#include <string.h>

#include "qrcodegen.h"

/* ---- names and codes ----------------------------------------------------------- */

bool ws_node_name_ok(const char *n)
{
    size_t k = n ? strlen(n) : 0;
    if (k < 1 || k > WS_NAME_MAX || n[0] == '-' || n[k - 1] == '-') return false;
    for (size_t i = 0; i < k; i++)
        if (!((n[i] >= 'a' && n[i] <= 'z') || (n[i] >= '0' && n[i] <= '9') || n[i] == '-')) return false;
    return true;
}

void ws_default_name(char out[WS_NAME_MAX + 1], const uint8_t mac[6])
{
    snprintf(out, WS_NAME_MAX + 1, "openowon-%02x%02x", mac[4], mac[5]);
}

void ws_ap_ssid(char out[33], const char *node)
{
    snprintf(out, 33, "OpenOWON-Setup-%s", node);
}

void ws_ap_pass(char out[WS_AP_PASS_LEN + 1], const uint8_t rnd[WS_AP_PASS_LEN])
{
    static const char abc[] = "abcdefghjkmnpqrstuvwxyz23456789";   /* nothing to misread */
    for (int i = 0; i < WS_AP_PASS_LEN; i++) out[i] = abc[rnd[i] % (sizeof abc - 1)];
    out[WS_AP_PASS_LEN] = 0;
}

static size_t put_escaped(char *out, size_t cap, size_t n, const char *s)
{
    for (; *s && n + 2 < cap; s++) {
        if (strchr("\\;,:\"", *s)) out[n++] = '\\';
        out[n++] = *s;
    }
    out[n] = 0;
    return n;
}

size_t ws_qr_text(char *out, size_t cap, const char *ssid, const char *pass)
{
    if (cap < 16) { if (cap) out[0] = 0; return 0; }
    bool wpa = pass && pass[0];
    size_t n = (size_t)snprintf(out, cap, "WIFI:T:%s;S:", wpa ? "WPA" : "nopass");
    n = put_escaped(out, cap, n, ssid ? ssid : "");
    if (wpa) {
        n += (size_t)snprintf(out + n, cap - n, ";P:");
        n = put_escaped(out, cap, n, pass);
    }
    n += (size_t)snprintf(out + n, cap - n, ";;");
    return n < cap ? n : cap - 1;
}

int ws_qr_bits(const char *text, uint8_t bits[WS_QR_BYTES])
{
    uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(6)], tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    if (!qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_LOW, 1, 6, qrcodegen_Mask_AUTO, true)) return 0;
    int n = qrcodegen_getSize(qr);
    memset(bits, 0, WS_QR_BYTES);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            if (qrcodegen_getModule(qr, x, y)) bits[(y * n + x) >> 3] |= (uint8_t)(1u << ((y * n + x) & 7));
    return n;
}

void ws_base64(const uint8_t *b, size_t n, char *o)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t k = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)b[i] << 16 | (i + 1 < n ? (uint32_t)b[i + 1] << 8 : 0u) | (i + 2 < n ? b[i + 2] : 0u);
        o[k++] = t[v >> 18 & 63];
        o[k++] = t[v >> 12 & 63];
        o[k++] = i + 1 < n ? t[v >> 6 & 63] : '=';
        o[k++] = i + 2 < n ? t[v & 63] : '=';
    }
    o[k] = 0;
}

size_t ws_qr_command(char *out, size_t cap, int slot, const uint8_t *bits, int size)
{
    size_t nb = ((size_t)size * (size_t)size + 7) / 8;
    char b64[4 * ((WS_QR_BYTES + 2) / 3) + 1];
    if (size < 21 || size > WS_QR_MAX) return 0;
    ws_base64(bits, nb, b64);
    int n = snprintf(out, cap, "SYST:LINK:QR %d,%d,\"%s\"", slot, size, b64);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

/* ---- saved networks -------------------------------------------------------------- */

static int find(const ws_list_t *l, const char *ssid)
{
    for (int i = 0; i < l->count; i++) if (!strcmp(l->n[i].ssid, ssid)) return i;
    return -1;
}

void ws_list_move(ws_list_t *l, int from, int to)
{
    if (from < 0 || from >= l->count || to < 0 || to >= l->count || from == to) return;
    ws_net_t t = l->n[from];
    if (from < to) memmove(&l->n[from], &l->n[from + 1], sizeof t * (size_t)(to - from));
    else memmove(&l->n[to + 1], &l->n[to], sizeof t * (size_t)(from - to));
    l->n[to] = t;
}

int ws_list_add(ws_list_t *l, const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0] || strlen(ssid) > 32 || (pass && strlen(pass) > 64)) return -1;
    int i = find(l, ssid);
    if (i < 0) {
        if (l->count < WS_NNETS) l->count++;
        i = l->count - 1;                       /* the last slot (dropping the oldest if full) */
    }
    snprintf(l->n[i].ssid, sizeof l->n[i].ssid, "%s", ssid);
    snprintf(l->n[i].pass, sizeof l->n[i].pass, "%s", pass ? pass : "");
    ws_list_move(l, i, 0);
    return 0;
}

void ws_list_forget(ws_list_t *l, const char *ssid)
{
    int i = find(l, ssid);
    if (i < 0) return;
    memmove(&l->n[i], &l->n[i + 1], sizeof l->n[0] * (size_t)(l->count - 1 - i));
    l->count--;
    memset(&l->n[l->count], 0, sizeof l->n[0]);
}

int ws_pick(const ws_list_t *l, const ws_seen_t *seen, int nseen)
{
    int best = -1, rssi = -1000;
    for (int s = 0; s < nseen; s++) {
        int i = find(l, seen[s].ssid);
        if (i >= 0 && seen[s].rssi > rssi) { best = i; rssi = seen[s].rssi; }
    }
    return best;
}

/* ---- the fallback machine --------------------------------------------------------- */

unsigned ws_init(ws_fsm_t *f, bool wifi_on, bool have_saved, uint32_t now)
{
    memset(f, 0, sizeof *f);
    f->have_saved = have_saved;
    if (!wifi_on) { f->mode = WS_OFF; return 0; }
    if (have_saved) {
        f->mode = WS_CONNECTING;
        f->since = f->last_try = now;
        f->timeout = WS_BOOT_MS;
        return WS_A_TRY_STA;
    }
    f->mode = WS_SETUP;
    f->ap = true;
    f->last_try = now;
    return WS_A_START_AP;
}

static unsigned enter_setup(ws_fsm_t *f, uint32_t now)
{
    f->mode = WS_SETUP;
    f->last_try = now;
    if (f->ap) return 0;
    f->ap = true;
    return WS_A_START_AP;
}

static unsigned leave_setup(ws_fsm_t *f)
{
    f->mode = WS_CONNECTED;
    if (!f->ap) return 0;
    f->ap = false;
    return WS_A_STOP_AP;
}

static bool page_busy(const ws_fsm_t *f, uint32_t now) { return f->page_seen && now - f->page_at < WS_PAGE_IDLE_MS; }

unsigned ws_tick(ws_fsm_t *f, uint32_t now)
{
    unsigned a = 0;
    switch (f->mode) {
    case WS_CONNECTING:
        if (now - f->since >= f->timeout) return enter_setup(f, now);
        if (f->quick && (int32_t)(now - f->quick_at) >= 0) {   /* the last attempt failed */
            f->quick = false;
            f->last_try = now;
            a |= WS_A_TRY_STA;
        } else if (now - f->last_try >= WS_RETRY_MS) { f->last_try = now; a |= WS_A_TRY_STA; }
        break;
    case WS_SETUP:
        if (f->sta_up && f->ap && !page_busy(f, now)) return leave_setup(f);
        if (f->have_saved && !f->sta_up && now - f->last_try >= WS_RETRY_MS) {
            f->last_try = now;
            a |= WS_A_TRY_STA;
        }
        break;
    default:
        break;
    }
    return a;
}

unsigned ws_ev_connected(ws_fsm_t *f, uint32_t now)
{
    if (f->mode == WS_OFF) return 0;
    f->sta_up = true;
    if (f->mode == WS_SETUP && page_busy(f, now)) return 0;   /* someone is using the page */
    return leave_setup(f);
}

unsigned ws_ev_disconnected(ws_fsm_t *f, uint32_t now)
{
    f->sta_up = false;
    if (f->mode == WS_CONNECTING) {            /* an attempt failed: try again shortly */
        f->quick = true;
        f->quick_at = now + WS_QUICK_RETRY_MS;
        return 0;
    }
    if (f->mode != WS_CONNECTED) return 0;
    f->mode = WS_CONNECTING;
    f->since = f->last_try = now;
    f->timeout = WS_DROP_MS;
    return WS_A_TRY_STA;
}

unsigned ws_ev_setup_request(ws_fsm_t *f, uint32_t now)
{
    if (f->mode == WS_OFF) return 0;
    return enter_setup(f, now);
}

void ws_ev_page_active(ws_fsm_t *f, uint32_t now)
{
    f->page_seen = true;
    f->page_at = now;
}

unsigned ws_ev_wifi_on(ws_fsm_t *f, bool on, uint32_t now)
{
    if (!on) {
        unsigned a = (f->ap ? WS_A_STOP_AP : 0u) | WS_A_STOP_STA;
        bool saved = f->have_saved;
        memset(f, 0, sizeof *f);
        f->have_saved = saved;
        f->mode = WS_OFF;
        return a;
    }
    if (f->mode != WS_OFF) return 0;
    return ws_init(f, true, f->have_saved, now);
}

void ws_join_start(ws_fsm_t *f, uint32_t now)
{
    (void)now;
    f->sta_up = false;                     /* the glue disconnects to try the new network */
}

unsigned ws_join_result(ws_fsm_t *f, ws_list_t *l, const char *ssid, const char *pass, bool ok,
                        uint32_t now)
{
    if (!ok) {                             /* the saved list stays as it was */
        f->sta_up = false;
        if (f->mode == WS_SETUP || f->mode == WS_OFF) return 0;
        if (!f->have_saved) return enter_setup(f, now);
        f->mode = WS_CONNECTING;           /* back to the saved networks, then setup */
        f->since = f->last_try = now;
        f->timeout = WS_BOOT_MS;
        return WS_A_TRY_STA;
    }
    ws_list_add(l, ssid, pass);
    f->have_saved = true;
    return ws_ev_connected(f, now);
}
