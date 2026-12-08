/* The web server: the page (a gzipped bundle built by scripts/web-bundle.py
 * and embedded in the firmware), one WebSocket per browser, and a small
 * JSON API for Wi-Fi setup, images and installs. */
#include "link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "web";
static httpd_handle_t srv;
static char pagepass[65];

/* ---- the bundle: "OOWB" u32 count, then [u16 path][path][u16 type][type][u32 len][gz] ---- */

extern const uint8_t web_bin_start[] asm("_binary_web_bin_start");
extern const uint8_t web_bin_end[] asm("_binary_web_bin_end");

typedef struct { char path[48], type[40]; const uint8_t *data; uint32_t len; } wfile_t;
static wfile_t files[32];
static int nfiles;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static void load_bundle(void)
{
    const uint8_t *p = web_bin_start, *e = web_bin_end;
    if (e - p < 8 || memcmp(p, "OOWB", 4)) { ESP_LOGW(TAG, "no page bundle"); return; }
    uint32_t n = rd32(p + 4);
    p += 8;
    for (uint32_t i = 0; i < n && nfiles < 32 && p + 2 <= e; i++) {
        wfile_t *f = &files[nfiles];
        uint16_t pl = rd16(p); p += 2;
        snprintf(f->path, sizeof f->path, "%.*s", pl, (const char *)p); p += pl;
        uint16_t tl = rd16(p); p += 2;
        snprintf(f->type, sizeof f->type, "%.*s", tl, (const char *)p); p += tl;
        f->len = rd32(p); p += 4;
        f->data = p; p += f->len;
        if (p > e) break;
        nfiles++;
    }
    ESP_LOGI(TAG, "page bundle: %d files", nfiles);
}

/* ---- the optional password (HTTP Basic, any user name) ---------------------------- */

static int b64v(char c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
         : c == '+' ? 62 : c == '/' ? 63 : -1;
}

static bool authorised(httpd_req_t *req)
{
    if (!pagepass[0]) return true;
    char h[200], dec[150];
    if (httpd_req_get_hdr_value_str(req, "Authorization", h, sizeof h) != ESP_OK || strncmp(h, "Basic ", 6)) goto no;
    size_t n = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (const char *s = h + 6; *s && *s != '='; s++) {
        int v = b64v(*s);
        if (v < 0) goto no;
        acc = acc << 6 | (uint32_t)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; if (n < sizeof dec - 1) dec[n++] = (char)(acc >> bits); }
    }
    dec[n] = 0;
    char *colon = strchr(dec, ':');
    if (colon && !strcmp(colon + 1, pagepass)) return true;
no:
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"OpenOWON Link\"");
    httpd_resp_send(req, "password needed", HTTPD_RESP_USE_STRLEN);
    return false;
}

/* ---- broadcasting to every page --------------------------------------------------- */

typedef struct { httpd_ws_type_t type; size_t len; uint8_t data[]; } bmsg_t;

/* Broadcasts run on the server's own task. A page that stopped reading (a
 * phone's tab whose network went away) made every send to it wait out the
 * timeout, the work queue filled ("ctrl socket queue full") and plain
 * requests waited 15 s (bench, 2026-12-06). So: a failed send closes that
 * client (a live page reconnects), sends give up after 1 s (web_start), and
 * reading batches are dropped, not queued, while the server is behind: the
 * page catches up from the next one. Text (state, display) always goes. */
static int pending;                          /* broadcasts queued, not yet sent (two tasks: atomic) */
#define BCAST_BIN_MAX 3                      /* reading batches allowed in the queue */

static void bcast_work(void *arg)
{
    bmsg_t *m = arg;
    size_t n = 8;
    int fds[8];
    if (httpd_get_client_list(srv, &n, fds) == ESP_OK) {
        for (size_t i = 0; i < n; i++) {
            if (httpd_ws_get_fd_info(srv, fds[i]) != HTTPD_WS_CLIENT_WEBSOCKET) continue;
            httpd_ws_frame_t f = { .type = m->type, .payload = m->data, .len = m->len, .final = true };
            if (httpd_ws_send_frame_async(srv, fds[i], &f) != ESP_OK)
                httpd_sess_trigger_close(srv, fds[i]);     /* gone or stuck: let it reconnect */
        }
    }
    free(m);
    __atomic_fetch_sub(&pending, 1, __ATOMIC_RELAXED);
}

static void bcast(httpd_ws_type_t type, const void *b, size_t n)
{
    if (!srv) return;
    if (type == HTTPD_WS_TYPE_BINARY && __atomic_load_n(&pending, __ATOMIC_RELAXED) >= BCAST_BIN_MAX) return;   /* behind: drop a batch */
    bmsg_t *m = malloc(sizeof *m + n);
    if (!m) return;
    m->type = type;
    m->len = n;
    memcpy(m->data, b, n);
    __atomic_fetch_add(&pending, 1, __ATOMIC_RELAXED);
    if (httpd_queue_work(srv, bcast_work, m) != ESP_OK) { free(m); __atomic_fetch_sub(&pending, 1, __ATOMIC_RELAXED); }
}

void web_broadcast_text(const char *json) { bcast(HTTPD_WS_TYPE_TEXT, json, strlen(json)); }
void web_broadcast_bin(const uint8_t *b, size_t n) { bcast(HTTPD_WS_TYPE_BINARY, b, n); }

/* ---- the WebSocket ------------------------------------------------------------------- */

static void ws_send_text(httpd_req_t *req, const char *s)
{
    httpd_ws_frame_t f = { .type = HTTPD_WS_TYPE_TEXT, .payload = (uint8_t *)s, .len = strlen(s), .final = true };
    httpd_ws_send_frame(req, &f);
}

static void ws_send_bin(void *ctx, const uint8_t *b, size_t n)
{
    httpd_ws_frame_t f = { .type = HTTPD_WS_TYPE_BINARY, .payload = (uint8_t *)b, .len = n, .final = true };
    httpd_ws_send_frame(ctx, &f);
}

static void send_wrapped(httpd_req_t *req, const char *t, const char *raw)
{
    size_t cap = strlen(raw) * 2 + 40;
    char *j = malloc(cap);
    if (!j) return;
    size_t k = (size_t)snprintf(j, cap, "{\"t\":\"%s\",\"raw\":\"", t);
    k += lu_json_esc(j + k, cap - k - 3, raw);
    strcpy(j + k, "\"}");
    ws_send_text(req, j);
    free(j);
}

/* "link-0.1.0+1a2b3c4d": the version and the first 8 hex digits of the
 * running app's ELF SHA-256, so an update (USB or the page) can be seen to
 * have taken: LINK_FW_VERSION alone is the same for every build. */
static const char *fw_id(void)
{
    static char id[40];
    if (!id[0]) {
        char sha[9] = "";
        esp_app_get_elf_sha256(sha, sizeof sha);
        snprintf(id, sizeof id, "%s+%s", LINK_FW_VERSION, sha);
    }
    return id;
}

static void hello(httpd_req_t *req)
{
    static const char *const kinds[] = { "none", "probing", "ours", "stock" };
    char b[700], e[200];
    lu_json_esc(e, sizeof e, link_idn());
    snprintf(b, sizeof b, "{\"t\":\"hello\",\"fw\":\"%s\",\"node\":\"%s\",\"meter\":\"%s\",\"idn\":\"%s\",\"usb_busy\":%s}",
             fw_id(), wifi_node(), kinds[link_meter()], e, link_usb_busy() ? "true" : "false");
    ws_send_text(req, b);
    const char *st = link_state_raw();
    if (st[0]) send_wrapped(req, "state", st);
    const char *se = link_settings_raw();
    if (se[0]) send_wrapped(req, "settings", se);
    const char *d = link_disp_json();
    if (d[0]) ws_send_text(req, d);
    wifi_json(b, sizeof b);
    ws_send_text(req, b);
    link_update_json(b, sizeof b);
    ws_send_text(req, b);
    link_backlog(ws_send_bin, req);
}

/* The page password covers the socket too: checked before the switch to
 * WebSocket (the handler itself never sees the handshake). */
static esp_err_t ws_auth(httpd_req_t *req)
{
    return authorised(req) ? ESP_OK : ESP_FAIL;
}

static esp_err_t ws_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        /* ESP-IDF 6.1 answers the handshake itself and never calls this for
         * it, so nothing can be sent here: the page asks with {"t":"hello"}
         * once open (one path, so a future ESP-IDF can't double the backlog).
         * The password is checked before the handshake (ws_auth). */
        return ESP_OK;
    }
    httpd_ws_frame_t f = { 0 };
    if (httpd_ws_recv_frame(req, &f, 0) != ESP_OK || f.len > 1024) return ESP_FAIL;
    char buf[1025];
    f.payload = (uint8_t *)buf;
    if (httpd_ws_recv_frame(req, &f, f.len) != ESP_OK) return ESP_FAIL;
    buf[f.len] = 0;
    if (f.type != HTTPD_WS_TYPE_TEXT) return ESP_OK;
    char t[16], s[sizeof ((link_req_t *)0)->line + 1], nm[48];   /* s: one more than fits, to spot a long line */
    long id = 0, v = 0;
    if (!lu_json_str(buf, "t", t, sizeof t)) return ESP_OK;
    lu_json_int(buf, "id", &id);
    link_req_t r = { .kind = REQ_CMD, .id = (int)id };
    if (!strcmp(t, "cmd") && lu_json_str(buf, "scpi", s, sizeof s)) {
        size_t n = strlen(s);
        if (n >= sizeof r.line) return ESP_OK;     /* too long: refused, never sent cut short */
        memcpy(r.line, s, n + 1);
    } else if (!strcmp(t, "set") && lu_json_str(buf, "name", nm, sizeof nm) && lu_json_int(buf, "value", &v)) {
        snprintf(r.line, sizeof r.line, "SYST:SETT %s,%ld", nm, v);
    } else if (!strcmp(t, "key") && lu_json_str(buf, "name", nm, 16)) {
        snprintf(r.line, sizeof r.line, "SYST:KEY %s", nm);
    } else if (!strcmp(t, "hello")) {
        hello(req);
        return ESP_OK;
    } else {
        return ESP_OK;
    }
    link_post(&r);
    return ESP_OK;
}

/* ---- static files ------------------------------------------------------------------------ */

static esp_err_t file_handler(httpd_req_t *req)
{
    char path[64];
    size_t n = strcspn(req->uri, "?");           /* the path, without a query */
    if (n >= sizeof path) return httpd_resp_send_404(req);
    memcpy(path, req->uri, n);
    path[n] = 0;
    if (!strcmp(path, "/")) strcpy(path, "/index.html");
    bool setup = !strcmp(path, "/setup.html") || !strncmp(path, "/css/", 5) || !strncmp(path, "/js/setup", 9);
    if (!setup && !authorised(req)) return ESP_OK;
    /* The build ID as the ETag of every file, and no-cache: browsers check
     * each time (a 304 if unchanged) and fetch them all after a Link update.
     * With max-age=3600 a browser kept the old app.js beside a new
     * index.html after an update and the page hung on "connecting..."
     * (bench, 2026-12-06). */
    char etag[48], inm[48] = "";
    snprintf(etag, sizeof etag, "\"%s\"", fw_id());
    httpd_req_get_hdr_value_str(req, "If-None-Match", inm, sizeof inm);
    for (int i = 0; i < nfiles; i++) {
        if (strcmp(files[i].path, path)) continue;
        httpd_resp_set_hdr(req, "ETag", etag);
        httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
        if (!strcmp(inm, etag)) {
            httpd_resp_set_status(req, "304 Not Modified");
            return httpd_resp_send(req, "", 0);
        }
        httpd_resp_set_type(req, files[i].type);
        httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
        return httpd_resp_send(req, (const char *)files[i].data, files[i].len);
    }
    /* Anything else, while the setup network is up: the setup page (captive portal). */
    char w[300];
    wifi_json(w, sizeof w);
    if (strstr(w, "\"ap\":true")) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/setup.html");
        return httpd_resp_send(req, "", 0);
    }
    httpd_resp_send_404(req);
    return ESP_OK;
}

/* ---- the API -------------------------------------------------------------------------------- */

static int body(httpd_req_t *req, char *out, size_t cap)
{
    if (req->content_len >= cap) return -1;
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, out + got, req->content_len - got);
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    out[got] = 0;
    return (int)got;
}

static esp_err_t json_reply(httpd_req_t *req, const char *j)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, j, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_wifilog(httpd_req_t *req)
{
    static char b[4096];                         /* 48 events */
    wifi_log_json(b, sizeof b);
    return json_reply(req, b);
}

static esp_err_t api_txpower_get(httpd_req_t *req)
{
    char b[80];
    wifi_txpower_json(b, sizeof b);
    return json_reply(req, b);
}

static esp_err_t api_txpower_post(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    char b[100], o[60];
    long q;
    if (body(req, b, sizeof b) < 0 || !lu_json_int(b, "qdbm", &q)) return json_reply(req, "{\"ok\":false}");
    int r = wifi_txpower_set((int)q);
    if (r < 0) return json_reply(req, "{\"ok\":false,\"why\":\"not connected, or busy\"}");
    snprintf(o, sizeof o, "{\"ok\":true,\"trying\":%d}", r);   /* saved if two joins at it work */
    return json_reply(req, o);
}

static esp_err_t api_txtrial(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    char b[100];
    long q, n = 10;
    if (body(req, b, sizeof b) < 0 || !lu_json_int(b, "qdbm", &q)) return json_reply(req, "{\"ok\":false}");
    lu_json_int(b, "n", &n);
    return json_reply(req, wifi_txtrial((int)q, (int)n) ? "{\"ok\":true}" : "{\"ok\":false,\"why\":\"not connected, or busy\"}");
}

static esp_err_t api_status(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    static const char *const kinds[] = { "none", "probing", "ours", "stock" };
    size_t len = 0;
    bool restore = false;
    bool have = update_image(0, &len, &restore) != NULL;
    char b[500], e[200];
    lu_json_esc(e, sizeof e, link_idn());
    snprintf(b, sizeof b, "{\"fw\":\"%s\",\"node\":\"%s\",\"meter\":\"%s\",\"idn\":\"%s\",\"wayback\":%s,"
             "\"image\":%s,\"image_len\":%u,\"image_restore\":%s,\"usb_busy\":%s,\"password\":%s,\"up_s\":%lu}",
             fw_id(), wifi_node(), kinds[link_meter()], e, update_way_back_ok() ? "true" : "false",
             have ? "true" : "false", (unsigned)len, restore ? "true" : "false",
             link_usb_busy() ? "true" : "false", pagepass[0] ? "true" : "false",
             (unsigned long)(esp_timer_get_time() / 1000000));
    return json_reply(req, b);
}

static esp_err_t api_scan(httpd_req_t *req)
{
    wifi_page_active();
    char *b = malloc(3000);
    if (!b) return ESP_FAIL;
    wifi_scan_json(b, 3000);
    json_reply(req, b);
    free(b);
    return ESP_OK;
}

static esp_err_t api_wifi_get(httpd_req_t *req)
{
    wifi_page_active();
    char b[1500];
    wifi_json(b, sizeof b);
    return json_reply(req, b);
}

static esp_err_t api_wifi_post(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    char b[400], ssid[40], pass[70], name[32] = "";
    if (body(req, b, sizeof b) < 0 || !lu_json_str(b, "ssid", ssid, sizeof ssid)) return json_reply(req, "{\"ok\":false}");
    if (!lu_json_str(b, "pass", pass, sizeof pass)) pass[0] = 0;
    lu_json_str(b, "name", name, sizeof name);
    bool ok = wifi_join(ssid, pass, name);
    return json_reply(req, ok ? "{\"ok\":true}" : "{\"ok\":false,\"why\":\"check the network name and node name\"}");
}

static esp_err_t api_forget(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    char b[200], ssid[40];
    if (body(req, b, sizeof b) >= 0 && lu_json_str(b, "ssid", ssid, sizeof ssid)) wifi_forget(ssid);
    return json_reply(req, "{\"ok\":true}");
}

static esp_err_t api_order(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    char b[100];
    long from, to;
    if (body(req, b, sizeof b) >= 0 && lu_json_int(b, "from", &from) && lu_json_int(b, "to", &to))
        wifi_order((int)from, (int)to);
    return json_reply(req, "{\"ok\":true}");
}

static esp_err_t api_setup(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    wifi_setup_request();
    return json_reply(req, "{\"ok\":true}");
}

/* An image upload, streamed into its partition (which: 0 uploaded, 1 way back). */
static esp_err_t upload(httpd_req_t *req, int which)
{
    if (!authorised(req)) return ESP_OK;
    char q[32] = "", v[4] = "0";
    httpd_req_get_url_query_str(req, q, sizeof q);
    httpd_query_key_value(q, "restore", v, sizeof v);
    if (link_busy()) return json_reply(req, "{\"ok\":false,\"why\":\"an install is running\"}");
    if (!update_begin(which, req->content_len)) return json_reply(req, "{\"ok\":false,\"why\":\"too big or empty\"}");
    static uint8_t buf[2048];
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, (char *)buf, sizeof buf);
        if (n <= 0) return json_reply(req, "{\"ok\":false,\"why\":\"upload interrupted\"}");
        if (!update_write(which, buf, (size_t)n)) return json_reply(req, "{\"ok\":false,\"why\":\"flash write failed\"}");
        got += (size_t)n;
    }
    char why[200], e[220], r[300];
    bool ok = update_finish(which, v[0] == '1', why, sizeof why);
    lu_json_esc(e, sizeof e, ok ? "" : why);
    snprintf(r, sizeof r, "{\"ok\":%s,\"why\":\"%s\"}", ok ? "true" : "false", e);
    return json_reply(req, r);
}
static esp_err_t api_image(httpd_req_t *req) { return upload(req, 0); }
static esp_err_t api_stock(httpd_req_t *req) { return upload(req, 1); }

static esp_err_t api_install(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    char b[200], c[16];
    long source = 0, entry = 0;
    if (body(req, b, sizeof b) < 0 || !lu_json_str(b, "confirm", c, sizeof c) || strcmp(c, "INSTALL"))
        return json_reply(req, "{\"ok\":false,\"why\":\"type INSTALL to confirm\"}");
    lu_json_int(b, "source", &source);
    lu_json_int(b, "entry", &entry);
    if (link_busy()) return json_reply(req, "{\"ok\":false,\"why\":\"an install is running (here or over USB)\"}");
    if (!update_way_back_ok()) return json_reply(req, "{\"ok\":false,\"why\":\"load the way back (stock V4.9.1) first\"}");
    link_req_t r = { .kind = REQ_INSTALL, .arg = source ? 1 : 0, .arg2 = entry ? 1 : 0 };
    return json_reply(req, link_post(&r) ? "{\"ok\":true}" : "{\"ok\":false,\"why\":\"busy\"}");
}

static esp_err_t api_calib(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    if (link_meter() != METER_OURS)
        return httpd_resp_send(req, "Only with OpenOWON running. On stock, save it with scripts/serial-dump.py.\n",
                               HTTPD_RESP_USE_STRLEN);
    static char out[4096];
    int st = 0;
    uint32_t ticket = link_query("CAL:FACT:LIST?");
    for (int i = 0; ticket && i < 60 && (st = link_query_result(ticket, out, sizeof out)) == 0; i++)
        vTaskDelay(pdMS_TO_TICKS(50));
    bool ok = ticket && st == 1;
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"openowon-calibration.txt\"");
    if (!ok) return httpd_resp_send(req, "no answer\n", HTTPD_RESP_USE_STRLEN);
    for (char *p = out; *p; p++) if (*p == ';') *p = '\n';
    return httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_ota(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    if (link_busy()) return json_reply(req, "{\"ok\":false}");
    const esp_partition_t *p = esp_ota_get_next_update_partition(NULL);
    esp_ota_handle_t h;
    if (!p || esp_ota_begin(p, req->content_len, &h) != ESP_OK) return json_reply(req, "{\"ok\":false}");
    static uint8_t buf[2048];
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, (char *)buf, sizeof buf);
        if (!got && n > 0 && !lu_esp_app_image(buf, (size_t)n)) {     /* the full image would brick the C3 */
            esp_ota_abort(h);
            return json_reply(req, "{\"ok\":false,\"why\":\"not a Link update image (the -c3-update.bin)\"}");
        }
        if (n <= 0 || esp_ota_write(h, buf, (size_t)n) != ESP_OK) { esp_ota_abort(h); return json_reply(req, "{\"ok\":false}"); }
        got += (size_t)n;
    }
    if (esp_ota_end(h) != ESP_OK || esp_ota_set_boot_partition(p) != ESP_OK) return json_reply(req, "{\"ok\":false}");
    json_reply(req, "{\"ok\":true}");
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_OK;
}

static esp_err_t api_password(httpd_req_t *req)
{
    if (!authorised(req)) return ESP_OK;
    char b[200], p[65];
    if (body(req, b, sizeof b) < 0 || !lu_json_str(b, "pass", p, sizeof p)) return json_reply(req, "{\"ok\":false}");
    snprintf(pagepass, sizeof pagepass, "%s", p);
    store_set_str("pagepass", pagepass);
    return json_reply(req, "{\"ok\":true}");
}

void web_start(void)
{
    store_get_str("pagepass", pagepass, sizeof pagepass);
    load_bundle();
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.max_uri_handlers = 24;
    c.uri_match_fn = httpd_uri_match_wildcard;
    c.lru_purge_enable = true;
    c.stack_size = 8192;
    c.max_open_sockets = 7;
    c.send_wait_timeout = 1;                 /* s: a stuck page can't hold the server (bcast) */
    if (httpd_start(&srv, &c) != ESP_OK) { ESP_LOGE(TAG, "no server"); return; }
    static const httpd_uri_t uris[] = {
        { .uri = "/ws", .method = HTTP_GET, .handler = ws_handler, .is_websocket = true, .ws_pre_handshake_cb = ws_auth },
        { .uri = "/api/status", .method = HTTP_GET, .handler = api_status },
        { .uri = "/api/wifilog", .method = HTTP_GET, .handler = api_wifilog },
        { .uri = "/api/txpower", .method = HTTP_GET, .handler = api_txpower_get },
        { .uri = "/api/txpower", .method = HTTP_POST, .handler = api_txpower_post },
        { .uri = "/api/txtrial", .method = HTTP_POST, .handler = api_txtrial },
        { .uri = "/api/scan", .method = HTTP_GET, .handler = api_scan },
        { .uri = "/api/wifi", .method = HTTP_GET, .handler = api_wifi_get },
        { .uri = "/api/wifi", .method = HTTP_POST, .handler = api_wifi_post },
        { .uri = "/api/forget", .method = HTTP_POST, .handler = api_forget },
        { .uri = "/api/order", .method = HTTP_POST, .handler = api_order },
        { .uri = "/api/setup", .method = HTTP_POST, .handler = api_setup },
        { .uri = "/api/image", .method = HTTP_POST, .handler = api_image },
        { .uri = "/api/stock", .method = HTTP_POST, .handler = api_stock },
        { .uri = "/api/install", .method = HTTP_POST, .handler = api_install },
        { .uri = "/api/calib", .method = HTTP_GET, .handler = api_calib },
        { .uri = "/api/ota", .method = HTTP_POST, .handler = api_ota },
        { .uri = "/api/password", .method = HTTP_POST, .handler = api_password },
        { .uri = "/*", .method = HTTP_GET, .handler = file_handler },
    };
    for (size_t i = 0; i < sizeof uris / sizeof uris[0]; i++) httpd_register_uri_handler(srv, &uris[i]);
}
