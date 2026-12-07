/* The two image partitions: an uploaded meter image (OpenOWON, or stock
 * for a restore) and the way back (stock V4.9.1, checked by SHA-256).
 * Each holds [u32 magic][u32 length][u32 restore flag][pad to 16][image]. */
#include "link.h"

#include <stdio.h>
#include <string.h>

#include "esp_partition.h"
#include "mupd.h"

#define MAGIC 0x4F4F5749u          /* "IWOO" */
#define HDR   16u

static const esp_partition_t *part(int which)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, which ? 0x41 : 0x40, NULL);
}

static size_t wrote[2], want[2];

bool update_begin(int which, size_t total)
{
    if (link_busy()) return false;                 /* never under an install */
    const esp_partition_t *p = part(which);
    if (!p || total + HDR > p->size || total < 64) return false;
    if (esp_partition_erase_range(p, 0, p->size) != ESP_OK) return false;
    wrote[which] = 0;
    want[which] = total;
    return true;
}

bool update_write(int which, const uint8_t *b, size_t n)
{
    const esp_partition_t *p = part(which);
    if (!p || wrote[which] + n > want[which]) return false;
    if (esp_partition_write(p, HDR + wrote[which], b, n) != ESP_OK) return false;
    wrote[which] += n;
    return true;
}

/* Each partition is mapped once and stays mapped: the installer reads the
 * image through this pointer while the web server may ask for the status
 * (review C2). Flash writes keep mapped regions coherent (IDF). */
static const uint8_t *map(int which, uint32_t *hdr)
{
    static const void *mapped[2];
    static esp_partition_mmap_handle_t mh[2];
    const esp_partition_t *p = part(which);
    if (!p) return NULL;
    if (!mapped[which] &&
        esp_partition_mmap(p, 0, p->size, ESP_PARTITION_MMAP_DATA, &mapped[which], &mh[which]) != ESP_OK) {
        mapped[which] = NULL;
        return NULL;
    }
    memcpy(hdr, mapped[which], 12);
    return mapped[which];
}

bool update_finish(int which, bool restore, char *why, size_t cap)
{
    const esp_partition_t *p = part(which);
    uint32_t hdr[3] = { MAGIC, (uint32_t)wrote[which], restore };
    if (!p || wrote[which] != want[which]) { snprintf(why, cap, "the upload was incomplete"); return false; }
    uint32_t h[3];
    const uint8_t *m = map(which, h);
    if (!m) { snprintf(why, cap, "can't read the image back"); return false; }
    const uint8_t *img = m + HDR;
    if (which == 1 && !mupd_is_stock_way_back(img, wrote[which])) {
        snprintf(why, cap, "that's not stock V4.9.1 (firmware/XDM1041_OS_V4.9.1_20260111.bin): SHA-256 differs");
        esp_partition_erase_range(p, 0, 4096);
        return false;
    }
    if (mupd_check(img, wrote[which], restore || which == 1, why, cap) < 0) {
        esp_partition_erase_range(p, 0, 4096);
        return false;
    }
    esp_partition_write(p, 0, hdr, sizeof hdr);   /* valid only once checked */
    return true;
}

const uint8_t *update_image(int which, size_t *len, bool *restore)
{
    uint32_t h[3];
    const uint8_t *m = map(which, h);
    if (!m || h[0] != MAGIC || h[1] < 64) return NULL;
    *len = h[1];
    if (restore) *restore = h[2] != 0 || which == 1;
    return m + HDR;
}

bool update_way_back_ok(void)
{
    size_t n;
    const uint8_t *img = update_image(1, &n, NULL);
    return img && mupd_is_stock_way_back(img, n);
}
