/* OpenOWON Link: the ESP32-C3 inside the meter (docs/link.md).
 *
 * Order matters at power-up: the reset wire is released first (it must
 * never hold the meter in reset), then storage, the meter link, Wi-Fi and
 * the web server. */
#include "board.h"
#include "esp_log.h"
#include "link.h"

void app_main(void)
{
    link_set_reset_pin();
    ESP_LOGI("main", "OpenOWON Link %s", LINK_FW_VERSION);
    store_init();
    link_start();
    wifi_start();
    web_start();
    tcp_start();
    link_alloc_backlog();
}
