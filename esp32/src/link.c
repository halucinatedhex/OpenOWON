/* The link task: both UARTs, the meter's stream, the multiplexer, the
 * updater. Everything that touches the meter goes through here, so the
 * order of bytes on its one serial line is decided in one place. */
#include "link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "linkproto.h"
#include "mupd.h"
#include "mux.h"

static const char *TAG = "link";

static QueueHandle_t reqs;
static SemaphoreHandle_t lock;          /* the strings the web server reads */
static lp_t lp;
static mux_t mux;
static mupd_t upd;
static bool updating;
static rg_t ring;
static rg_item_t *ring_mem;

static meter_kind_t kind = METER_NONE;
static char idn[96], state_raw[220], settings_raw[4096], disp_json[4 * 96 + 32];   /* 4 escaped fields + the frame */
static uint32_t last_heard, probe_at, setup_seen = UINT32_MAX;
static uint32_t last_record, last_claim;          /* link records; our last SYST:LINK ON */
static int reclaims;                               /* re-claims since the last record */
static bool was_raw;                     /* the last pass was in raw mode (an installer) */
static int probe_i;
static char cfg[16];

/* the one HTTP query in flight (link_query): owned here, polled by the caller */
static struct { uint32_t ticket; int id; int state; char out[4096]; } qbox;   /* state: 0 waiting, 1 done, -1 failed */
/* the SCPI port's one line in flight (link_tcp_send): the same shape */
static struct { uint32_t ticket; int id; int state; char out[4096]; } tbox;
static uint32_t next_ticket = 1;
/* probing: the baud that last answered, and how many probes in a row failed there */
static uint32_t cur_baud = LINK_BAUD;
static int ping_fail;

/* readings batched for the pages */
static rg_item_t batch[48];
static int nbatch;
static uint32_t batch_at;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

/* ---- the meter's reset wire ---------------------------------------------- */

void link_set_reset_pin(void)
{
    gpio_config_t c = { .pin_bit_mask = 1ull << PIN_METER_RESET, .mode = GPIO_MODE_INPUT_OUTPUT_OD,
                        .pull_up_en = 0, .pull_down_en = 0, .intr_type = GPIO_INTR_DISABLE };
    gpio_set_level(PIN_METER_RESET, 1);   /* open drain: 1 = released, never driven high */
    gpio_config(&c);
    gpio_set_level(PIN_METER_RESET, 1);
}

static void reset_line(void *ctx, bool low) { (void)ctx; gpio_set_level(PIN_METER_RESET, low ? 0 : 1); }

/* ---- the multiplexer's ends -------------------------------------------------- */

static uint32_t uart_baud(void);
/* In raw mode (an installer on USB) the meter is OWON's bootloader, always
 * 115200, whatever rate probing has left the UART at: set before the first
 * byte (`start`) goes out (bench, 2026-12-04: a computer-side install over
 * a probing C3). */
static void to_meter(void *c, const uint8_t *b, size_t n)
{
    (void)c;
    if (mux_raw(&mux) && uart_baud() != LINK_BAUD) uart_set_baudrate(METER_UART, LINK_BAUD);
    uart_write_bytes(METER_UART, b, n);
}
/* The computer side is the C3's own USB serial port (it replaced the meter's
 * CH340 board). A short timeout: with no program reading the port, writes
 * are dropped rather than stalling the link. */
static void to_usb(void *c, const uint8_t *b, size_t n)
{
    (void)c;
    usb_serial_jtag_write_bytes(b, n, pdMS_TO_TICKS(20));
}
static uint32_t mux_now(void *c) { (void)c; return now_ms(); }

static void broadcast_reply(int id, const char *line, bool timeout)
{
    char *j = malloc(strlen(line ? line : "") * 2 + 80);
    if (!j) return;
    char *e = malloc(strlen(line ? line : "") * 2 + 8);
    if (!e) { free(j); return; }
    lu_json_esc(e, strlen(line ? line : "") * 2 + 8, line ? line : "");
    sprintf(j, "{\"t\":\"reply\",\"id\":%d,\"line\":\"%s\",\"timeout\":%s}", id, e, timeout ? "true" : "false");
    web_broadcast_text(j);
    free(e);
    free(j);
}

static int probe_id, list_id;
static uint32_t uart_baud(void);
/* a page's command: the multiplexer's id -> the page's own id for the reply */
static struct { int mux, page; } cmd_map[8];

static void on_reply(void *c, int id, const char *line, bool timeout)
{
    (void)c;
    if (id && id == qbox.id) {
        xSemaphoreTake(lock, portMAX_DELAY);
        if (!timeout && line) snprintf(qbox.out, sizeof qbox.out, "%s", line);
        qbox.state = timeout || !line ? -1 : 1;
        qbox.id = 0;
        xSemaphoreGive(lock);
        return;
    }
    if (id && id == tbox.id) {
        xSemaphoreTake(lock, portMAX_DELAY);
        if (!timeout && line) snprintf(tbox.out, sizeof tbox.out, "%s", line);
        tbox.state = timeout || !line ? -1 : 1;
        tbox.id = 0;
        xSemaphoreGive(lock);
        return;
    }
    if (id == probe_id) {
        probe_id = 0;
        if (timeout || !line) { ping_fail++; return; }
        ping_fail = 0;
        cur_baud = uart_baud();
        xSemaphoreTake(lock, portMAX_DELAY);
        snprintf(idn, sizeof idn, "%s", line);
        xSemaphoreGive(lock);
        if (strstr(line, "OpenOWON") || strstr(line, "XDM1241-OPEN")) {
            ESP_LOGI(TAG, "OpenOWON answered at %d baud: claiming the link", (int)LINK_BAUD);
            mux_send(&mux, "SYST:LINK ON", MUX_NOREPLY);
            last_claim = last_record = now_ms();
            reclaims = 0;
            uart_wait_tx_done(METER_UART, pdMS_TO_TICKS(50));
            uart_set_baudrate(METER_UART, LINK_BAUD);     /* the meter switches to 115200 */
            cur_baud = LINK_BAUD;
            kind = METER_OURS;
            cfg[0] = 0;
            setup_seen = UINT32_MAX;
        } else if (strstr(line, "OWON")) {
            kind = METER_STOCK;
        }
        last_heard = now_ms();
        char e[200], j[260];                          /* with the identity: the page shows it */
        lu_json_esc(e, sizeof e, line);
        snprintf(j, sizeof j, "{\"t\":\"hello\",\"meter\":\"%s\",\"idn\":\"%s\"}", kind == METER_OURS ? "ours" : "stock", e);
        web_broadcast_text(j);
        return;
    }
    if (id == list_id) {
        list_id = 0;
        if (timeout || !line) return;
        xSemaphoreTake(lock, portMAX_DELAY);
        snprintf(settings_raw, sizeof settings_raw, "%s", line);
        xSemaphoreGive(lock);
        char *j = malloc(sizeof settings_raw * 2 + 40);
        if (j) {
            strcpy(j, "{\"t\":\"settings\",\"raw\":\"");
            size_t k = strlen(j);
            k += lu_json_esc(j + k, sizeof settings_raw * 2, line);
            strcpy(j + k, "\"}");
            web_broadcast_text(j);
            free(j);
        }
        return;
    }
    for (int i = 0; i < 8; i++) {
        if (cmd_map[i].mux != id || !id) continue;
        cmd_map[i].mux = 0;
        broadcast_reply(cmd_map[i].page, line, timeout);
        return;
    }
}

static const mux_io_t mux_io = { NULL, to_meter, to_usb, on_reply, mux_now };

/* ---- the stream ----------------------------------------------------------------- */

static void flush_batch(void)
{
    if (!nbatch) return;
    uint8_t f[RG_FRAME_HDR + sizeof batch / sizeof batch[0] * RG_FRAME_ITEM];
    size_t n = rg_frame(batch, (uint16_t)nbatch, f, sizeof f);
    if (n) web_broadcast_bin(f, n);
    nbatch = 0;
}

static void on_reading(void *c, const lp_reading_t *r)
{
    (void)c;
    rg_item_t it = { r->seq, (float)r->value, r->has_sec ? (float)r->sec : 0.0f, (uint8_t)r->flags };
    xSemaphoreTake(lock, portMAX_DELAY);
    rg_push(&ring, &it);
    xSemaphoreGive(lock);
    if (!nbatch) batch_at = now_ms();
    batch[nbatch++] = it;
    if (nbatch == (int)(sizeof batch / sizeof batch[0])) flush_batch();
    last_heard = last_record = now_ms();
    reclaims = 0;
}

static void on_display(void *c, const char *const f[4])
{
    (void)c;
    char e[4][96];
    for (int i = 0; i < 4; i++) lu_json_esc(e[i], sizeof e[i], f[i]);
    xSemaphoreTake(lock, portMAX_DELAY);
    snprintf(disp_json, sizeof disp_json, "{\"t\":\"disp\",\"f\":[\"%s\",\"%s\",\"%s\",\"%s\"]}", e[0], e[1], e[2], e[3]);
    xSemaphoreGive(lock);
    web_broadcast_text(disp_json);
    last_heard = last_record = now_ms();
    reclaims = 0;
}

static void send_wifi_to_meter(void);

static void on_state(void *c, const char *t)
{
    (void)c;
    xSemaphoreTake(lock, portMAX_DELAY);
    snprintf(state_raw, sizeof state_raw, "%s", t);
    xSemaphoreGive(lock);
    last_heard = last_record = now_ms();
    reclaims = 0;
    /* (USB serial has no baud rate: the computer side needs no setting) */
    char v[16];
    if (lu_state_get(t, "cfg", v, sizeof v) && strcmp(v, cfg)) {   /* a setting changed: list again */
        snprintf(cfg, sizeof cfg, "%s", v);
        list_id = mux_send(&mux, "SYST:SETT:LIST?", MUX_MARKED);
    }
    long setup = lu_state_int(t, "setup", -1);
    if (setup >= 0) {
        if (setup_seen != UINT32_MAX && (uint32_t)setup != setup_seen) wifi_setup_request();
        if (setup_seen == UINT32_MAX) send_wifi_to_meter();         /* first state after a claim */
        setup_seen = (uint32_t)setup;
    }
    long w = lu_state_int(t, "wifi", 1);
    wifi_radio(w != 0);
    char *j = malloc(strlen(t) * 2 + 40);
    if (j) {
        strcpy(j, "{\"t\":\"state\",\"raw\":\"");
        size_t k = strlen(j);
        k += lu_json_esc(j + k, strlen(t) * 2 + 8, t);
        strcpy(j + k, "\"}");
        web_broadcast_text(j);
        free(j);
    }
}

static void on_pass(void *c, const uint8_t *b, size_t n) { (void)c; mux_from_meter(&mux, b, n); }

static const lp_cb_t lp_cb = { NULL, on_reading, on_display, on_state, on_pass, NULL };

/* ---- what the meter shows about Wi-Fi ----------------------------------------- */

static void send_wifi_to_meter(void)
{
    if (kind != METER_OURS) return;
    char st[12], ssid[33], node[25], ip[16], ap[33], pass[17], line[300];
    int rssi;
    wifi_report(st, ssid, node, ip, &rssi, ap, pass);
    char es[70], en[52], ea[70], ep[36];
    /* SCPI strings: a quote is doubled */
    const char *src[4] = { ssid, node, ap, pass };
    char *dst[4] = { es, en, ea, ep };
    size_t cap[4] = { sizeof es, sizeof en, sizeof ea, sizeof ep };
    for (int i = 0; i < 4; i++) {
        size_t k = 0;
        for (const char *s = src[i]; *s && k + 2 < cap[i]; s++) {
            if ((unsigned char)*s < 0x20) continue;          /* a newline would split the command */
            if (*s == '"') dst[i][k++] = '"';
            dst[i][k++] = *s;
        }
        dst[i][k] = 0;
    }
    snprintf(line, sizeof line, "SYST:LINK:WIFI \"%s\",\"%s\",\"%s\",\"%s\",%d,\"%s\",\"%s\"", st, es, en, ip, rssi, ea, ep);
    for (char *p = line; *p; p++) if ((unsigned char)*p < 0x20) *p = ' ';
    mux_send(&mux, line, MUX_NOREPLY);
    if (strcmp(st, "setup")) return;
    /* the two QR codes the meter's page shows: join, then open the page */
    static uint8_t bits[WS_QR_BYTES];
    static char text[160], cmd[WS_QR_CMD_MAX];
    ws_qr_text(text, sizeof text, ap, pass);
    int n = ws_qr_bits(text, bits);
    if (n && ws_qr_command(cmd, sizeof cmd, 0, bits, n)) mux_send(&mux, cmd, MUX_NOREPLY);
    snprintf(text, sizeof text, "http://%s/", ip[0] ? ip : "192.168.4.1");
    n = ws_qr_bits(text, bits);
    if (n && ws_qr_command(cmd, sizeof cmd, 1, bits, n)) mux_send(&mux, cmd, MUX_NOREPLY);
}

/* ---- the updater ------------------------------------------------------------------ */

static void upd_write(void *c, const uint8_t *b, size_t n) { (void)c; uart_write_bytes(METER_UART, b, n); }
static uint32_t upd_now(void *c) { (void)c; return now_ms(); }
static char upd_log[200];
static void upd_say(void *c, const char *m)
{
    (void)c;
    ESP_LOGI(TAG, "update: %s", m);
    snprintf(upd_log, sizeof upd_log, "%s", m);
}
static const mupd_io_t upd_io = { NULL, upd_write, upd_now, reset_line, upd_say };

static const char *upd_state_name(mupd_state_t s)
{
    static const char *const n[] = { "idle", "idn", "reset", "wire", "enter", "drain", "area", "count",
                                     "packs", "done", "failed" };
    return n[s];
}

void link_update_json(char *out, size_t cap)
{
    char e[220], l[220];
    lu_json_esc(e, sizeof e, mupd_error(&upd));
    lu_json_esc(l, sizeof l, upd_log);
    snprintf(out, cap, "{\"t\":\"upd\",\"state\":\"%s\",\"pack\":%d,\"npacks\":%d,\"erase_ms\":%lu,"
             "\"error\":\"%s\",\"log\":\"%s\",\"active\":%s}", upd_state_name(mupd_state(&upd)), upd.pack,
             upd.npacks, (unsigned long)upd.erase_ms, e, l, updating ? "true" : "false");
}

static void start_install(int source, int entry)
{
    size_t len;
    bool restore = false;
    if (!update_way_back_ok()) { upd_say(NULL, "load the way back (stock V4.9.1) first"); return; }
    const uint8_t *img = update_image(source, &len, &restore);   /* stays mapped until the next upload */
    if (!img) { upd_say(NULL, "no image stored"); return; }
    mux_hold(&mux, true);
    updating = true;
    uart_set_baudrate(METER_UART, LINK_BAUD);         /* the bootloader's rate */
    /* OpenOWON restarts itself; anything else needs the reset wire, if the
     * owner says it's fitted, or a power cycle at the meter (the page says so) */
    mupd_entry_t e = entry == 1 ? MUPD_ENTRY_WIRE : kind == METER_OURS ? MUPD_ENTRY_DIAG_RESET : MUPD_ENTRY_WAIT;
    mupd_start(&upd, &upd_io, img, len, restore || source == 1, e);
}

static void finish_install(void)
{
    char j[600];
    link_update_json(j, sizeof j);
    web_broadcast_text(j);
    updating = false;
    mux_hold(&mux, false);
    lp_init(&lp, &lp_cb);                             /* a fresh start for the stream */
    memset(cmd_map, 0, sizeof cmd_map);
    if (qbox.id) { qbox.id = 0; qbox.state = -1; }
    if (tbox.id) { tbox.id = 0; tbox.state = -1; }
    kind = METER_NONE;                                /* probe again: a new firmware */
    ping_fail = 3;                                    /* and at every baud: it may be stock now */
    probe_at = now_ms() + 3000;                        /* let it boot */
}

/* ---- probing ------------------------------------------------------------------------ */

static const uint32_t bauds[] = { 115200, 57600, 38400, 19200, 9600 };
static uint32_t uart_baud(void);

static uint32_t uart_baud(void)
{
    uint32_t b = 0;
    uart_get_baudrate(METER_UART, &b);
    return b;
}

/* *IDN? at the baud that last answered; only after three misses there,
 * the other rates in turn (from the top each time round). The baud is
 * changed only between probes, never under a reply. */
static void probe(uint32_t t)
{
    if (probe_id || (int32_t)(t - probe_at) < 0) return;
    uint32_t b = cur_baud;
    if (ping_fail >= 3) {
        b = bauds[probe_i];
        probe_i = (probe_i + 1) % (int)(sizeof bauds / sizeof bauds[0]);
    } else {
        probe_i = 0;
    }
    if (uart_baud() != b) uart_set_baudrate(METER_UART, b);
    probe_id = mux_send(&mux, "*IDN?", MUX_LINE);
    probe_at = t + 1200;
}

/* ---- the task ------------------------------------------------------------------------- */

static void handle(const link_req_t *r)
{
    switch (r->kind) {
    case REQ_CMD: {
        /* stock gets nothing but *IDN? (CLAUDE.md): page commands only to OpenOWON */
        if (!lu_allowed(r->line) || updating || kind != METER_OURS) { broadcast_reply(r->id, "refused", true); break; }
        bool q = strchr(r->line, '?') != NULL;
        int id = mux_send(&mux, r->line, q ? MUX_MARKED : MUX_NOREPLY);
        if (id < 0) { broadcast_reply(r->id, "busy", true); break; }
        if (!q) break;
        for (int i = 0; i < 8; i++) if (!cmd_map[i].mux) { cmd_map[i].mux = id; cmd_map[i].page = r->id; break; }
        break;
    }
    case REQ_QUERY: {
        int id = (updating || kind != METER_OURS || !lu_allowed(r->line)) ? -1 : mux_send(&mux, r->line, MUX_MARKED);
        xSemaphoreTake(lock, portMAX_DELAY);
        if (qbox.ticket == r->ticket) {
            if (id < 0) qbox.state = -1;
            else qbox.id = id;
        }
        xSemaphoreGive(lock);
        break;
    }
    case REQ_TCP: {
        /* Only to our firmware in link mode (the marked replies need it), and
         * never during an install: a stock meter gets nothing over the network. */
        bool q = strchr(r->line, '?') != NULL;
        int id = (updating || kind != METER_OURS) ? -1 : mux_send(&mux, r->line, q ? MUX_MARKED : MUX_NOREPLY);
        xSemaphoreTake(lock, portMAX_DELAY);
        if (tbox.ticket == r->ticket) {
            if (id < 0) tbox.state = -1;
            else if (!q) tbox.state = 1;
            else tbox.id = id;
        }
        xSemaphoreGive(lock);
        break;
    }
    case REQ_INSTALL:
        if (!updating && !mux_raw(&mux)) start_install(r->arg, r->arg2);
        break;
    case REQ_WIFI_STATUS: {
        send_wifi_to_meter();
        char j[1500];
        wifi_json(j, sizeof j);
        web_broadcast_text(j);
        break;
    }
    }
}

uint32_t link_query(const char *scpi)
{
    link_req_t r = { .kind = REQ_QUERY };
    snprintf(r.line, sizeof r.line, "%s", scpi);
    xSemaphoreTake(lock, portMAX_DELAY);
    r.ticket = qbox.ticket = next_ticket++;
    qbox.state = 0;
    qbox.id = 0;
    qbox.out[0] = 0;
    xSemaphoreGive(lock);
    return link_post(&r) ? r.ticket : 0;
}

uint32_t link_tcp_send(const char *line, bool *query)
{
    *query = strchr(line, '?') != NULL;
    if (!lu_allowed(line)) return 0;
    link_req_t r = { .kind = REQ_TCP };
    snprintf(r.line, sizeof r.line, "%s", line);
    xSemaphoreTake(lock, portMAX_DELAY);
    r.ticket = tbox.ticket = next_ticket++;
    tbox.state = 0;
    tbox.id = 0;
    tbox.out[0] = 0;
    xSemaphoreGive(lock);
    return link_post(&r) ? r.ticket : 0;
}

int link_tcp_result(uint32_t ticket, char *out, size_t cap)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    int st = tbox.ticket != ticket ? -1 : tbox.state;
    if (st == 1) snprintf(out, cap, "%s", tbox.out);
    xSemaphoreGive(lock);
    return st;
}

int link_query_result(uint32_t ticket, char *out, size_t cap)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    int st = qbox.ticket != ticket ? -1 : qbox.state;
    if (st == 1) snprintf(out, cap, "%s", qbox.out);
    xSemaphoreGive(lock);
    return st;
}

bool link_busy(void) { return updating || mux_raw(&mux); }

static void task(void *arg)
{
    (void)arg;
    static uint8_t b[512];
    uint32_t upd_report = 0;
    for (;;) {
        /* Yield a tick every pass, whatever arrives: with the meter switched
         * off its TX line sits low, the UART sees an endless break, reads
         * never wait, and this task (priority 10) starved app_main before
         * Wi-Fi started (bench, 2026-12-04). 1 ms still far outpaces 115200. */
        vTaskDelay(1);
        link_req_t r;
        while (xQueueReceive(reqs, &r, 0) == pdTRUE) handle(&r);

        int n;
        while ((n = usb_serial_jtag_read_bytes(b, sizeof b, 0)) > 0)   /* all of it: see the RX size */
            mux_from_usb(&mux, b, (size_t)n);

        /* At least one tick, whatever the tick rate: a 0-tick read never
         * blocks, and this task (priority 10) would starve the rest. */
        n = uart_read_bytes(METER_UART, b, sizeof b, pdMS_TO_TICKS(5) ? pdMS_TO_TICKS(5) : 1);
        if (n > 0) {
            last_heard = now_ms();                     /* any byte: it's there (a long reply too) */
            if (updating) mupd_rx(&upd, b, (size_t)n);
            else if (mux_raw(&mux)) mux_from_meter(&mux, b, (size_t)n);
            else lp_feed(&lp, b, (size_t)n);
        }

        uint32_t t = now_ms();
        if (updating) {
            mupd_tick(&upd);
            if (t - upd_report >= 250) {
                upd_report = t;
                char j[600];
                link_update_json(j, sizeof j);
                web_broadcast_text(j);
            }
            if (mupd_state(&upd) == MUPD_DONE || mupd_state(&upd) == MUPD_FAILED) finish_install();
            continue;
        }
        mux_tick(&mux);
        if (nbatch && t - batch_at >= 100) flush_batch();
        if (mux_raw(&mux)) { was_raw = true; continue; }   /* an installer on USB owns the line */
        if (was_raw) {                                  /* it's done: maybe a new firmware, and */
            was_raw = false;                            /* a rebooted meter is out of link mode */
            lp_init(&lp, &lp_cb);
            probe_id = 0;
            kind = METER_NONE;
            ping_fail = 0;                              /* 115200 first: what an install leaves */
            cur_baud = LINK_BAUD;
            probe_at = t + 3000;                        /* let it boot */
        }
        if (kind == METER_OURS && t - last_heard > 5000) {   /* reset or switched off */
            ESP_LOGI(TAG, "meter silent: probing again");
            kind = METER_PROBING;
            probe_at = t;
        }
        if (kind == METER_OURS && lu_reclaim_due(t, last_record, last_claim)) {
            /* talking, but no records: link mode went off (a USB program's
             * SYST:LINK OFF through the mux). Claim it again. */
            if (reclaims++ == 0) {
                ESP_LOGI(TAG, "no link records: claiming the link again");
                mux_send(&mux, "SYST:LINK ON", MUX_NOREPLY);
                last_claim = t;
            } else {                                    /* not understood: off link mode the */
                ESP_LOGI(TAG, "still no records: probing again");   /* meter may be at its own baud */
                reclaims = 0;
                kind = METER_PROBING;
                probe_at = t;
            }
        }
        if (kind == METER_NONE || kind == METER_PROBING || kind == METER_STOCK) {
            if (kind == METER_NONE) kind = METER_PROBING;
            if (kind == METER_STOCK && t - last_heard < 10000) continue;
            probe(t);
        }
    }
}

void link_start(void)
{
    reqs = xQueueCreate(16, sizeof(link_req_t));
    lock = xSemaphoreCreateMutex();
    rg_init(&ring, NULL, 0);                    /* sized by link_alloc_backlog, after Wi-Fi */
    uart_config_t c = { .baud_rate = LINK_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                        .source_clk = UART_SCLK_DEFAULT };
    uart_driver_install(METER_UART, 4096, 12288, 0, NULL, 0);
    uart_param_config(METER_UART, &c);
    uart_set_pin(METER_UART, PIN_METER_TX, PIN_METER_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    /* RX holds a whole bootloader pack (10,240 bytes) and then some: the
     * driver drops what doesn't fit (its ISR ignores a full ring buffer), and
     * an installer sends each pack in one burst. With 4 KB the first install
     * through the C3 lost part of pack 1 (bench, 2026-12-04). */
    usb_serial_jtag_driver_config_t u = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    u.rx_buffer_size = 12288;
    u.tx_buffer_size = 4096;
    usb_serial_jtag_driver_install(&u);
    lp_init(&lp, &lp_cb);
    mux_init(&mux, &mux_io);
    xTaskCreate(task, "link", 8192, NULL, 10, NULL);
}

/* The backlog takes what RAM is left once Wi-Fi and the web server are up,
 * keeping BACKLOG_RESERVE free for sockets and frames: at start-up a fixed
 * 96 KB left the Wi-Fi driver unable to allocate its beacon (first bench
 * boot, 2026-12-04). */
void link_alloc_backlog(void)
{
    size_t free_b = heap_caps_get_free_size(MALLOC_CAP_8BIT);
    size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    size_t room = free_b > BACKLOG_RESERVE ? free_b - BACKLOG_RESERVE : 0;
    if (room > big) room = big;
    size_t n = room / sizeof(rg_item_t);
    if (n > BACKLOG_ITEMS) n = BACKLOG_ITEMS;
    rg_item_t *m = n >= 64 ? calloc(n, sizeof *m) : NULL;
    if (!m) n = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    ring_mem = m;
    rg_init(&ring, ring_mem, (uint32_t)n);
    xSemaphoreGive(lock);
    ESP_LOGI(TAG, "backlog: %u readings (%u KB); heap free %u KB, largest block %u KB",
             (unsigned)n, (unsigned)(n * sizeof *m / 1024), (unsigned)(free_b / 1024), (unsigned)(big / 1024));
}

bool link_post(const link_req_t *r) { return xQueueSend(reqs, r, pdMS_TO_TICKS(100)) == pdTRUE; }
meter_kind_t link_meter(void) { return kind; }
bool link_usb_busy(void) { return mux_raw(&mux); }

static const char *copy(const char *s)
{
    static char b[4][4096];
    static int i;
    i = (i + 1) % 4;
    xSemaphoreTake(lock, portMAX_DELAY);
    snprintf(b[i], sizeof b[i], "%s", s);
    xSemaphoreGive(lock);
    return b[i];
}
const char *link_idn(void) { return copy(idn); }
const char *link_state_raw(void) { return copy(state_raw); }
const char *link_settings_raw(void) { return copy(settings_raw); }
const char *link_disp_json(void) { return copy(disp_json); }

void link_backlog(void (*send)(void *ctx, const uint8_t *frame, size_t n), void *ctx)
{
    static uint8_t f[RG_FRAME_HDR + 256 * RG_FRAME_ITEM];
    static rg_item_t it[256];
    xSemaphoreTake(lock, portMAX_DELAY);
    uint32_t total = rg_count(&ring);
    xSemaphoreGive(lock);
    for (uint32_t i = 0; i < total; ) {
        uint16_t k = 0;
        xSemaphoreTake(lock, portMAX_DELAY);
        while (k < 256 && i < total) rg_at(&ring, i++, &it[k++]);
        xSemaphoreGive(lock);
        size_t n = rg_frame(it, k, f, sizeof f);
        if (n) send(ctx, f, n);
    }
}
