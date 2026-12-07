/* SCPI over TCP: a raw socket on port LINK_SCPI_PORT (5025), the
 * convention instrument software uses (sigrok's conn=tcp-raw/<host>/5025;
 * RustyMeter through socat). docs/link.md "SCPI over the network".
 *
 * One client at a time; a second waits in the backlog until the first
 * leaves. Each line goes to the meter through the link task like a page
 * command: on the page's allowlist (nothing that enters the bootloader or
 * writes the factory page), to OpenOWON only, never during an install.
 * A query's reply lines come back, each ending in '\n'; a command without
 * '?' gets nothing back, as on the meter's own port. A refused or
 * unanswered query gets nothing either: the client's timeout says so. */
#include <errno.h>
#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link.h"
#include "linkutil.h"
#include "lwip/sockets.h"

static const char *TAG = "tcp";

#define TCP_REPLY_WAIT_MS 3000u      /* the mux gives the meter 1 s; marked replies a little longer */
#define TCP_IDLE_MS   (10u * 60u * 1000u)   /* a client silent this long has gone (keepalive is slow) */

static int client = -1;
static lu_lines_t lines;
static char out[4096];               /* the link task's reply box is this size */

static void on_line(void *ctx, const char *s)
{
    (void)ctx;
    bool q;
    uint32_t t = link_tcp_send(s, &q);
    if (!t || !q) return;
    int st = 0;
    for (uint32_t w = 0; w < TCP_REPLY_WAIT_MS && (st = link_tcp_result(t, out, sizeof out)) == 0; w += 10)
        vTaskDelay(pdMS_TO_TICKS(10));
    if (st != 1 || !out[0]) return;
    size_t n = strlen(out);
    out[n++] = '\n';
    for (size_t k = 0; k < n;) {
        int m = send(client, out + k, n - k, 0);
        if (m <= 0) return;
        k += (size_t)m;
    }
}

static void serve(int c)
{
    client = c;
    lu_lines_init(&lines);
    struct timeval tv = { .tv_sec = 0, .tv_usec = 200000 };
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int one = 1;
    setsockopt(c, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    TickType_t heard = xTaskGetTickCount();
    uint8_t b[256];
    for (;;) {
        int n = recv(c, b, sizeof b, 0);
        if (n == 0) break;                                   /* closed */
        if (n < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) break;
            if ((xTaskGetTickCount() - heard) * portTICK_PERIOD_MS > TCP_IDLE_MS) break;
            continue;
        }
        heard = xTaskGetTickCount();
        lu_lines_feed(&lines, b, (size_t)n, on_line, NULL);
    }
    close(c);
    client = -1;
}

static void task(void *arg)
{
    (void)arg;
    for (;;) {
        int ls = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (ls < 0) { vTaskDelay(pdMS_TO_TICKS(1000)); continue; }
        int one = 1;
        setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(LINK_SCPI_PORT),
                                 .sin_addr.s_addr = htonl(INADDR_ANY) };
        if (bind(ls, (struct sockaddr *)&a, sizeof a) || listen(ls, 1)) {
            close(ls);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        ESP_LOGI(TAG, "SCPI on port %d", LINK_SCPI_PORT);
        for (;;) {
            int c = accept(ls, NULL, NULL);
            if (c < 0) break;
            serve(c);
        }
        close(ls);
    }
}

void tcp_start(void)
{
    xTaskCreate(task, "scpi-tcp", 4096, NULL, 4, NULL);
}
