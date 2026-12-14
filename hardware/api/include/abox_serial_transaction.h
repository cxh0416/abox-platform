#ifndef ABOX_SERIAL_TRANSACTION_H
#define ABOX_SERIAL_TRANSACTION_H
#include <stdint.h>
#include "abox_uart.h"

/* One product serial port, one transaction owner. Receive is armed after
 * blocking TX and a flush of turnaround noise and local echo. A bounded queue
 * preserves idle-delimited chunks; overflow or UART errors fail the request.
 * Poll and cancellation belong to one task; callbacks execute in the ISR. */
#ifndef ABOX_SERIAL_TRANSACTION_CHUNK_SIZE
#define ABOX_SERIAL_TRANSACTION_CHUNK_SIZE 64U
#endif
#ifndef ABOX_SERIAL_TRANSACTION_SLOTS
#define ABOX_SERIAL_TRANSACTION_SLOTS 4U
#endif
#if ABOX_SERIAL_TRANSACTION_SLOTS < 2 || ABOX_SERIAL_TRANSACTION_SLOTS > 255 || ABOX_SERIAL_TRANSACTION_CHUNK_SIZE < 1 || ABOX_SERIAL_TRANSACTION_CHUNK_SIZE > 65535
#error "Invalid serial transaction queue dimensions"
#endif
typedef struct {
    uint8_t rx[ABOX_SERIAL_TRANSACTION_CHUNK_SIZE];
    uint8_t chunks[ABOX_SERIAL_TRANSACTION_SLOTS][ABOX_SERIAL_TRANSACTION_CHUNK_SIZE];
    uint16_t sizes[ABOX_SERIAL_TRANSACTION_SLOTS];
    uint8_t head, tail, error;
    ABoxUartId uart;
    ABoxUartEvents events;
} ABoxSerialTransaction;

/* Bind this instance before use; replaces the serial port event callbacks. */
int ABoxSerialTransaction_Init(ABoxSerialTransaction *transaction, ABoxUartId uart);
/* On success, wait for TC and return the transceiver to receive before returning. */
typedef int (*ABoxSerialTransactionSend)(ABoxUartId uart, const uint8_t *data,
                                        uint16_t size, uint32_t timeout_ms);
int ABoxSerialTransaction_BeginWithSend(ABoxSerialTransaction *transaction,
    const uint8_t *request, uint16_t size, uint32_t timeout_ms, ABoxSerialTransactionSend send);
int ABoxSerialTransaction_Begin(ABoxSerialTransaction *transaction,
                                const uint8_t *request, uint16_t size, uint32_t timeout_ms);
/* 1 = chunk copied, 0 = no chunk yet, -1 = transport error/overflow or too
 * small a destination. No chunk is consumed on an undersized destination. */
int ABoxSerialTransaction_Take(ABoxSerialTransaction *transaction,
                               uint8_t *destination, uint16_t capacity, uint16_t *length);
int ABoxSerialTransaction_End(ABoxSerialTransaction *transaction);
#endif
