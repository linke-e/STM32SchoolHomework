/**
 * crc16.h — CRC-16/MODBUS (UART_PROTOCOL v1.2 §2.2, frozen).
 *
 * poly 0x8005 (reflected 0xA001), init 0xFFFF, refin/refout true, xorout 0.
 * Computation range: version byte .. last payload byte (no SOF, no CRC).
 * Wire order of the CRC field: low byte first.
 * Check value: CRC-16/MODBUS("123456789") = 0x4B37 (TV-CRC-001).
 */
#ifndef CRC16_H
#define CRC16_H

#include <stdint.h>
#include <stddef.h>

/* Table-driven one-shot over a buffer (start value 0xFFFF). */
uint16_t crc16_modbus(const uint8_t *data, size_t len);

/* Streaming update used by the incremental frame decoder. */
uint16_t crc16_update(uint16_t crc, uint8_t byte);

/* Bitwise reference implementation; used by the boot self-test to
 * cross-check the table against the definition (TV-CRC-007 analogue). */
uint16_t crc16_modbus_bitwise(const uint8_t *data, size_t len);

/* Boot-time self-test: TV-CRC-001/002/003/004 check values plus
 * table-vs-bitwise equality over the deterministic TV-CRC-007 sequence.
 * Returns 0 = PASS, non-zero = index of the failed check. */
int crc16_selftest(void);

#endif /* CRC16_H */
