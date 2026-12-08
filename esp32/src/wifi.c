/* Wi-Fi: the wsetup fallback machine carried out on ESP-IDF. Station on the
 * saved networks, the setup network (an access point with a captive portal
 * and a random password) when none works, mDNS as <node>.local. */
#include "link.h"
#include "board.h"

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mdns.h"

static const char *TAG = "wifi";

static SemaphoreHandle_t lock;
static esp_netif_t *sta_if, *ap_if;
static ws_fsm_t fsm;
static ws_list_t nets;
static char node[WS_NAME_MAX + 1], ap_ssid[33], ap_pass[WS_AP_PASS_LEN + 1];
static bool radio_on = true, started, ap_up;

/* The last 16 Wi-Fi events, for /api/wifilog: in the meter the C3's log
 * output goes to an unconnected pin, so this is how a join problem is seen.
 * ev: T attempt (rssi of the network picked), D disconnected (why: the
 * reason code), C connected (rssi), S setup network on, X setup network off,
 * B boot (why: esp_reset_reason, so a brown-out shows), L trial started
 * (why: joins), O a trial join with no answer in 20 s, E trial over (why:
 * joins that worked), R saved power back to the default (setup mode). Each
 * entry carries the transmit power then in use (txq, 0.25 dBm). */
#define WLOG_N 48
static uint32_t now_ms(void);
static struct { uint32_t t; char ev; uint16_t why; int8_t rssi; uint8_t txq; } wlog[WLOG_N];
static unsigned wlog_n;
static int txq_saved = LINK_WIFI_MAX_TX_QDBM;     /* the setting (NVS "txq") */
static int txq_now = LINK_WIFI_MAX_TX_QDBM;       /* in use: the setting, or a trial's level */

static portMUX_TYPE wlog_mux = portMUX_INITIALIZER_UNLOCKED;   /* written from events, ticks and try_sta */

static void wlog_add(char ev, uint16_t why, int8_t rssi)
{
    uint32_t t = now_ms();
    taskENTER_CRITICAL(&wlog_mux);
    unsigned i = wlog_n++ % WLOG_N;
    wlog[i].t = t;
    wlog[i].ev = ev;
    wlog[i].why = why;
    wlog[i].rssi = rssi;
    wlog[i].txq = (uint8_t)txq_now;
    taskEXIT_CRITICAL(&wlog_mux);
}

size_t wifi_log_json(char *out, size_t cap)
{
    static __typeof__(wlog) w;                   /* a copy: no formatting inside the critical section */
    taskENTER_CRITICAL(&wlog_mux);
    memcpy(w, wlog, sizeof w);
    unsigned n = wlog_n;
    taskEXIT_CRITICAL(&wlog_mux);
    size_t k = (size_t)snprintf(out, cap, "{\"now\":%lu,\"events\":[", (unsigned long)now_ms());
    unsigned first = n > WLOG_N ? n - WLOG_N : 0;
    for (unsigned j = first; j < n && k < cap; j++) {
        unsigned i = j % WLOG_N;
        k += (size_t)snprintf(out + k, cap - k, "%s{\"t\":%lu,\"ev\":\"%c\",\"why\":%u,\"rssi\":%d,\"txq\":%u}",
                              j == first ? "" : ",", (unsigned long)w[i].t, w[i].ev,
                              (unsigned)w[i].why, (int)w[i].rssi, (unsigned)w[i].txq);
    }
    if (k < cap) k += (size_t)snprintf(out + k, cap - k, "]}");
    return k < cap ? k : cap - 1;
}

static void tx_cap(void)
{
    esp_wifi_set_max_tx_power((int8_t)txq_now);
}
static int try_idx;
static char ip[16];
static int rssi;
static char join_ssid[33], join_pass[65], join_msg[96];
static bool joining;
static uint32_t join_at;
static int join_state;          /* 0 idle, 1 trying, 2 ok, 3 failed */
static bool want_try;           /* a station attempt, run by the tick task (it scans) */
/* A transmit-power trial (bench): joins at one level, then back to the saved
 * one. While it runs the fallback machine hears nothing of its drops, so
 * setup mode can't start in the middle of it. */
static lu_trial_t trial;
static int trial_save = -1, trial_ok;   /* trial_save: a level to save if every join works (POST /api/txpower) */
static bool in_trial, trial_wait, trial_answer;
static uint32_t trial_at, trial_join_at;          /* trial_join_at: 0, or when to join */
#define TRIAL_SETTLE_MS 2000   /* leave, then wait: rejoining at once is refused (203) while the router still has us */

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void sta_config(const char *ssid, const char *pass)
{
    wifi_config_t c = { 0 };
    /* Both fields are fixed-size, not C strings: a 32-byte SSID or a 64-hex
     * key fills its field with no terminator. */
    memcpy(c.sta.ssid, ssid, strnlen(ssid, sizeof c.sta.ssid));
    memcpy(c.sta.password, pass, strnlen(pass, sizeof c.sta.password));
    c.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    esp_wifi_set_config(WIFI_IF_STA, &c);
}

/* The trial over (done, or cut short by the radio, setup mode or a join):
 * a pending level is saved only if every join worked; back to the saved one. */
static void trial_end(void)
{
    if (!in_trial) return;
    if (trial_save >= 0 && !trial.active && trial_ok == trial.n) {
        int32_t q = txq_saved = trial_save;
        store_set_blob("txq", &q, sizeof q);
    }
    trial_save = -1;
    in_trial = trial_wait = trial_answer = false;
    trial_join_at = 0;
    trial.active = false;
    txq_now = txq_saved;
    tx_cap();
    wlog_add('E', (uint16_t)trial_ok, 0);
}

static void start_ap(void)
{
    wifi_config_t c = { 0 };
    /* An SSID is up to 32 bytes, not a C string: a full 32 must not lose its
     * last character to a terminator. */
    size_t n = strnlen(ap_ssid, sizeof c.ap.ssid);
    memcpy(c.ap.ssid, ap_ssid, n);
    c.ap.ssid_len = (uint8_t)n;
    snprintf((char *)c.ap.password, sizeof c.ap.password, "%s", ap_pass);
    c.ap.authmode = WIFI_AUTH_WPA2_PSK;
    c.ap.max_connection = 4;
    c.ap.channel = 6;
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &c);
    trial_end();
    if (txq_saved != LINK_WIFI_MAX_TX_QDBM) {    /* no network at the saved level: back to the default for good */
        int32_t q = txq_saved = LINK_WIFI_MAX_TX_QDBM;
        store_set_blob("txq", &q, sizeof q);
        wlog_add('R', (uint16_t)q, 0);
    }
    txq_now = txq_saved;
    tx_cap();
    ap_up = true;
    wlog_add('S', 0, 0);
    ESP_LOGI(TAG, "setup mode: %s", ap_ssid);
    /* Also on the C3's own USB console (only reachable with the board in
     * hand), for bench use without the meter's Wi-Fi page. */
    ESP_LOGI(TAG, "setup password: %s  (page: http://192.168.4.1/)", ap_pass);
}

static void stop_ap(void)
{
    esp_wifi_set_mode(WIFI_MODE_STA);
    ap_up = false;
    wlog_add('X', 0, 0);
}

static void try_sta(void)
{
    if (!nets.count) return;
    /* the strongest saved network in range, else the next one in turn */
    wifi_scan_config_t sc = { 0 };
    int pick = -1;
    if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
        uint16_t n = 20;
        wifi_ap_record_t rec[20];
        esp_wifi_scan_get_ap_records(&n, rec);
        ws_seen_t seen[20];
        for (int i = 0; i < n; i++) {
            snprintf(seen[i].ssid, sizeof seen[i].ssid, "%s", (const char *)rec[i].ssid);
            seen[i].rssi = rec[i].rssi;
        }
        pick = ws_pick(&nets, seen, n);
        int8_t r = 0;
        for (int i = 0; pick >= 0 && i < n; i++)
            if (!strcmp(seen[i].ssid, nets.n[pick].ssid)) { r = (int8_t)seen[i].rssi; break; }
        wlog_add('T', pick >= 0 ? 0 : 1, r);       /* why 1: no saved network seen in the scan */
    }
    if (pick < 0) pick = try_idx++ % nets.count;
    sta_config(nets.n[pick].ssid, nets.n[pick].pass);
    esp_wifi_disconnect();
    esp_wifi_connect();
}

static void act(unsigned a)
{
    if (a & WS_A_STOP_STA) { esp_wifi_disconnect(); }
    if (a & WS_A_STOP_AP) stop_ap();
    if (a & WS_A_START_AP) start_ap();
    if (a & WS_A_TRY_STA) want_try = true;
    if (a) {
        link_req_t r = { .kind = REQ_WIFI_STATUS };
        link_post(&r);
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    xSemaphoreTake(lock, portMAX_DELAY);
    uint32_t t = now_ms();
    unsigned a = 0;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        /* An IPv6 link-local address, so mDNS answers AAAA too: without
         * one, macOS and iOS wait ~5 s for it on every openowon-*.local
         * lookup (bench, 2026-12-04). */
        esp_netif_create_ip6_linklocal(sta_if);
        xSemaphoreGive(lock);
        return;
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(ip, sizeof ip, IPSTR, IP2STR(&e->ip_info.ip));
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) rssi = ap.rssi;
        if (in_trial) {
            if (!trial_join_at) { trial_answer = true; trial_ok++; }   /* not a late one from the join before */
        } else if (joining) {
            joining = false;
            join_state = 2;
            snprintf(join_msg, sizeof join_msg, "Connected: http://%s.local (%s)", node, ip);
            a |= ws_join_result(&fsm, &nets, join_ssid, join_pass, true, t);
            store_set_blob("nets", &nets, sizeof nets);
        } else {
            a |= ws_ev_connected(&fsm, t);
        }
        ESP_LOGI(TAG, "connected: %s", ip);
        wlog_add('C', 0, (int8_t)rssi);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *e = data;
        ip[0] = 0;
        wlog_add('D', e->reason, e->rssi);
        if (e->reason == WIFI_REASON_ASSOC_LEAVE) {      /* our own disconnect, before a new try */
            xSemaphoreGive(lock);
            return;
        }
        if (in_trial) {
            if (!trial_join_at) trial_answer = true;   /* not a late one from the join before */
        } else if (joining) {
            joining = false;
            join_state = 3;
            snprintf(join_msg, sizeof join_msg, "%s",
                     e->reason == WIFI_REASON_NO_AP_FOUND ? "Network not found" :
                     e->reason == WIFI_REASON_AUTH_FAIL || e->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT
                         || e->reason == WIFI_REASON_HANDSHAKE_TIMEOUT ? "Wrong password" : "Couldn't join");
            a |= ws_join_result(&fsm, &nets, join_ssid, join_pass, false, t);   /* saved ones again, or setup */
        } else {
            a |= ws_ev_disconnected(&fsm, t);
        }
    }
    act(a);
    xSemaphoreGive(lock);
    link_req_t r = { .kind = REQ_WIFI_STATUS };     /* the meter's page and the browsers, every change */
    link_post(&r);
}

/* Captive portal: every DNS question gets the setup network's own address. */
static void dns_task(void *arg)
{
    (void)arg;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY) };
    bind(s, (struct sockaddr *)&a, sizeof a);
    uint8_t b[512];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        int n = recvfrom(s, b, sizeof b - 16, 0, (struct sockaddr *)&from, &fl);
        if (n < 12 || !ap_up) continue;
        b[2] = 0x81; b[3] = 0x80;                 /* a response, no error */
        b[6] = 0; b[7] = 1;                       /* one answer */
        b[8] = b[9] = b[10] = b[11] = 0;
        int q = 12;
        while (q < n && b[q]) q += b[q] + 1;      /* the name */
        q += 5;                                   /* zero, type, class */
        if (q > n) continue;
        static const uint8_t ans[] = { 0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1 };
        memcpy(b + q, ans, sizeof ans);
        sendto(s, b, (size_t)q + sizeof ans, 0, (struct sockaddr *)&from, fl);
    }
}

static void tick_task(void *arg)
{
    (void)arg;
    for (int n = 1;; n++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (n % 10 == 0) {                         /* a status line every 10 s (console) */
            wifi_sta_list_t sl = { 0 };
            uint8_t ch = 0;
            wifi_second_chan_t ch2;
            int8_t q = 0;
            if (ap_up) esp_wifi_ap_get_sta_list(&sl);
            esp_wifi_get_channel(&ch, &ch2);
            esp_wifi_get_max_tx_power(&q);
            ESP_LOGI(TAG, "status: setup network %s, %d phone(s) joined, channel %u, tx %d.%02d dBm, heap %u KB",
                     ap_up ? ap_ssid : "off", sl.num, ch, q / 4, (q % 4) * 25,
                     (unsigned)(esp_get_free_heap_size() / 1024));
        }
        xSemaphoreTake(lock, portMAX_DELAY);
        if (joining && now_ms() - join_at > 20000) {
            joining = false;
            join_state = 3;
            snprintf(join_msg, sizeof join_msg, "No answer from the network (no address)");
        }
        if (in_trial) {
            if (trial_wait && !trial_answer && !trial_join_at && now_ms() - trial_at > 20000) { wlog_add('O', 0, 0); trial_answer = true; }
            if (!trial_wait || trial_answer) {
                int q = lu_trial_next(&trial);
                trial_wait = trial_answer = false;
                if (q < 0) {                       /* over: the saved level, and a join if the last one failed */
                    trial_end();
                    if (!ip[0]) want_try = true;
                } else {
                    txq_now = q;
                    tx_cap();
                    esp_wifi_disconnect();
                    trial_wait = true;
                    trial_join_at = now_ms() + TRIAL_SETTLE_MS;
                    trial_at = trial_join_at;
                }
            }
            if (trial_join_at && (int32_t)(now_ms() - trial_join_at) >= 0) { trial_join_at = 0; want_try = true; }
        }
        act(ws_tick(&fsm, now_ms()));
        bool go = want_try && !joining;
        want_try = false;
        xSemaphoreGive(lock);
        if (go) try_sta();                         /* scans: not under the lock, not in an event */
    }
}

void wifi_start(void)
{
    lock = xSemaphoreCreateMutex();
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (!store_get_str("node", node, sizeof node) || !ws_node_name_ok(node)) ws_default_name(node, mac);
    snprintf(ap_pass, sizeof ap_pass, "%s", WS_AP_PASS);   /* fixed; an old random "appass" is left unread */
    ws_ap_ssid(ap_ssid, node);
    if (!store_get_blob("nets", &nets, sizeof nets) || nets.count > WS_NNETS) memset(&nets, 0, sizeof nets);
    int32_t q;
    if (store_get_blob("txq", &q, sizeof q)) txq_saved = lu_txq_clamp((int)q);
    txq_now = txq_saved;
    wlog_add('B', (uint16_t)esp_reset_reason(), 0);

    esp_netif_init();
    esp_event_loop_create_default();
    sta_if = esp_netif_create_default_wifi_sta();
    ap_if = esp_netif_create_default_wifi_ap();
    esp_netif_set_hostname(sta_if, node);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    tx_cap();
    /* No modem sleep: the page is live, and sleep put ~200 ms on every
     * packet (bench, 2026-12-04). The meter powers the C3 anyway. */
    esp_wifi_set_ps(WIFI_PS_NONE);
    started = true;
    mdns_init();
    mdns_hostname_set(node);
    mdns_instance_name_set("OpenOWON Link");
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
    mdns_service_add(NULL, "_scpi-raw", "_tcp", LINK_SCPI_PORT, NULL, 0);   /* the instrument convention */
    xTaskCreate(dns_task, "dns", 3072, NULL, 5, NULL);
    xSemaphoreTake(lock, portMAX_DELAY);
    act(ws_init(&fsm, radio_on, nets.count > 0, now_ms()));
    xSemaphoreGive(lock);
    xTaskCreate(tick_task, "wsetup", 4096, NULL, 5, NULL);
}

void wifi_page_active(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    ws_ev_page_active(&fsm, now_ms());
    xSemaphoreGive(lock);
}

bool wifi_join(const char *ssid, const char *pass, const char *name)
{
    if (!ssid[0] || strlen(ssid) > 32 || strlen(pass) > 64) return false;
    if (name && name[0] && !ws_node_name_ok(name)) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    trial_end();
    if (name && name[0] && strcmp(name, node)) {
        snprintf(node, sizeof node, "%s", name);
        store_set_str("node", node);
        ws_ap_ssid(ap_ssid, node);
        esp_netif_set_hostname(sta_if, node);
        mdns_hostname_set(node);
    }
    snprintf(join_ssid, sizeof join_ssid, "%s", ssid);
    snprintf(join_pass, sizeof join_pass, "%s", pass);
    joining = true;
    join_state = 1;
    join_at = now_ms();
    snprintf(join_msg, sizeof join_msg, "Trying %s...", ssid);
    ws_ev_page_active(&fsm, join_at);
    ws_join_start(&fsm, join_at);
    sta_config(ssid, pass);
    esp_wifi_disconnect();
    esp_wifi_connect();
    xSemaphoreGive(lock);
    return true;
}

void wifi_forget(const char *ssid)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    ws_list_forget(&nets, ssid);
    fsm.have_saved = nets.count > 0;
    store_set_blob("nets", &nets, sizeof nets);
    xSemaphoreGive(lock);
}

void wifi_order(int from, int to)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    ws_list_move(&nets, from, to);
    store_set_blob("nets", &nets, sizeof nets);
    xSemaphoreGive(lock);
}

int wifi_scan_json(char *out, size_t cap)
{
    wifi_scan_config_t sc = { 0 };
    size_t k = (size_t)snprintf(out, cap, "[");
    if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
        uint16_t n = 24;
        wifi_ap_record_t rec[24];
        esp_wifi_scan_get_ap_records(&n, rec);
        for (int i = 0; i < n && k < cap - 120; i++) {
            char e[70];
            lu_json_esc(e, sizeof e, (const char *)rec[i].ssid);
            if (!e[0]) continue;
            k += (size_t)snprintf(out + k, cap - k, "%s{\"ssid\":\"%s\",\"rssi\":%d,\"secure\":%s}", k > 1 ? "," : "",
                                  e, rec[i].rssi, rec[i].authmode != WIFI_AUTH_OPEN ? "true" : "false");
        }
    }
    k += (size_t)snprintf(out + k, cap - k, "]");
    return (int)k;
}

static const char *mode_name(void)
{
    return !radio_on ? "off" : fsm.mode == WS_SETUP ? "setup" : fsm.mode == WS_CONNECTED ? "connected" : "connecting";
}

void wifi_json(char *out, size_t cap)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    char m[200], s[1200];
    lu_json_esc(m, sizeof m, join_msg);
    size_t k = (size_t)snprintf(s, sizeof s, "[");
    for (int i = 0; i < nets.count; i++) {
        char e[70];
        lu_json_esc(e, sizeof e, nets.n[i].ssid);
        k += (size_t)snprintf(s + k, sizeof s - k, "%s\"%s\"", i ? "," : "", e);
    }
    snprintf(s + k, sizeof s - k, "]");
    snprintf(out, cap, "{\"t\":\"wifi\",\"state\":\"%s\",\"node\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,"
             "\"ap\":%s,\"join\":%d,\"msg\":\"%s\",\"saved\":%s}", mode_name(), node, ip, rssi,
             ap_up ? "true" : "false", join_state, m, s);
    xSemaphoreGive(lock);
}

void wifi_setup_request(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    trial_end();
    act(ws_ev_setup_request(&fsm, now_ms()));
    xSemaphoreGive(lock);
}

void wifi_radio(bool on)
{
    if (!lock || on == radio_on) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    trial_end();
    radio_on = on;
    unsigned a = ws_ev_wifi_on(&fsm, on, now_ms());
    if (!on) { act(a); esp_wifi_stop(); }
    else { esp_wifi_start(); tx_cap(); act(a); }
    xSemaphoreGive(lock);
}

void wifi_report(char *state, char *ssid, char *nd, char *ipo, int *r, char *aps, char *app)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    snprintf(state, 12, "%s", mode_name());
    wifi_config_t c;
    ssid[0] = 0;
    if (fsm.sta_up && esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK) snprintf(ssid, 33, "%s", (const char *)c.sta.ssid);
    snprintf(nd, 25, "%s", node);
    snprintf(ipo, 16, "%s", fsm.mode == WS_SETUP && !fsm.sta_up ? "192.168.4.1" : ip);
    *r = fsm.sta_up ? rssi : 0;
    snprintf(aps, 33, "%s", fsm.mode == WS_SETUP ? ap_ssid : "");
    snprintf(app, 17, "%s", fsm.mode == WS_SETUP ? ap_pass : "");
    xSemaphoreGive(lock);
}

const char *wifi_node(void) { return node; }

/* Transmit power (bench): the saved level, and a trial at another one. */
void wifi_txpower_json(char *out, size_t cap)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    snprintf(out, cap, "{\"qdbm\":%d,\"now\":%d,\"trial\":%s,\"trying\":%d}", txq_saved, txq_now,
             in_trial ? "true" : "false", trial_save);
    xSemaphoreGive(lock);
}

static bool trial_start_locked(int qdbm, int n)
{
    bool ok = started && radio_on && !ap_up && !joining && !in_trial && nets.count && ip[0];
    if (ok) {
        lu_trial_start(&trial, qdbm, n);
        in_trial = true;
        trial_wait = trial_answer = false;
        trial_join_at = 0;
        trial_ok = 0;
        wlog_add('L', (uint16_t)trial.n, 0);
    }
    return ok;
}

/* A new saved level is tried first (two joins) and saved only if both work:
 * a level that can't join never becomes the setting. -1: not connected or
 * busy, nothing changed. */
int wifi_txpower_set(int qdbm)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    int q = lu_txq_clamp(qdbm);
    bool ok = q == txq_saved || trial_start_locked(q, 2);
    if (ok && q != txq_saved) trial_save = q;
    xSemaphoreGive(lock);
    return ok ? q : -1;
}

bool wifi_txtrial(int qdbm, int n)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = trial_start_locked(qdbm, n);
    xSemaphoreGive(lock);
    return ok;
}
