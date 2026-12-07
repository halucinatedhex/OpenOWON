/* Settings that survive power cycles, in NVS: saved networks, node name,
 * page password, the setup network's password, image lengths. */
#include "link.h"

#include <string.h>

#include "nvs.h"
#include "nvs_flash.h"

static nvs_handle_t h;

void store_init(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    nvs_open("link", NVS_READWRITE, &h);
}

bool store_get_str(const char *key, char *out, size_t cap)
{
    size_t n = cap;
    if (nvs_get_str(h, key, out, &n) != ESP_OK) { if (cap) out[0] = 0; return false; }
    return true;
}

void store_set_str(const char *key, const char *v)
{
    nvs_set_str(h, key, v);
    nvs_commit(h);
}

bool store_get_blob(const char *key, void *out, size_t len)
{
    size_t n = len;
    return nvs_get_blob(h, key, out, &n) == ESP_OK && n == len;
}

void store_set_blob(const char *key, const void *v, size_t len)
{
    nvs_set_blob(h, key, v, len);
    nvs_commit(h);
}
