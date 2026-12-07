/* A byte queue between serial_write and the USART transmit interrupt.
 *
 * One producer (the main loop) and one consumer (the interrupt): head is
 * written only by txq_put, tail only by txq_get, so no lock is needed on a
 * single-core MCU. One slot is kept free to tell full from empty.
 */
#ifndef TXQ_H
#define TXQ_H

#include <stddef.h>
#include <stdint.h>

#define TXQ_SIZE 1024

typedef struct {
    uint8_t buf[TXQ_SIZE];
    volatile uint16_t head, tail;
} txq_t;

/* Copies as many bytes as fit; returns how many were accepted. */
size_t txq_put(txq_t *q, const uint8_t *s, size_t n);
/* The next byte, or -1 when empty. */
int    txq_get(txq_t *q);
size_t txq_free(const txq_t *q);

#endif
