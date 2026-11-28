/**
 * selftest.h — boot-time self-tests (protocol mandatory gates).
 */
#ifndef SELFTEST_H
#define SELFTEST_H

#include <stdint.h>

/* runs crc16_selftest(); returns 0 = PASS, non-zero = failing check */
uint8_t app_selftest_run(void);

#endif /* SELFTEST_H */
