/* See txq.h. */
#include "txq.h"

size_t txq_free(const txq_t *q)
{
    uint16_t used = (uint16_t)((q->head + TXQ_SIZE - q->tail) % TXQ_SIZE);
    return TXQ_SIZE - 1u - used;
}

size_t txq_put(txq_t *q, const uint8_t *s, size_t n)
{
    size_t i = 0;
    uint16_t h = q->head;
    while (i < n) {
        uint16_t next = (uint16_t)((h + 1u) % TXQ_SIZE);
        if (next == q->tail) break;
        q->buf[h] = s[i++];
        h = next;
    }
    __asm__ volatile("" ::: "memory");     /* the bytes before the index the interrupt reads */
    q->head = h;
    return i;
}

int txq_get(txq_t *q)
{
    uint16_t t = q->tail;
    if (t == q->head) return -1;
    int c = q->buf[t];
    q->tail = (uint16_t)((t + 1u) % TXQ_SIZE);
    return c;
}
