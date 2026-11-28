/**
 * bsp_i2c.h — I2C1 glue for BH1750 (interrupt-based 2-byte reads).
 */
#ifndef BSP_I2C_H
#define BSP_I2C_H

#include <stdint.h>

void    bsp_i2c_init(void);
/* returns 0 = sensor ACKed at its address (blocking, init phase only) */
uint8_t bsp_i2c_device_ready(void);
/* blocking one-byte command write (init phase only); 0 = ok */
uint8_t bsp_i2c_write_cmd(uint8_t cmd);
/* start non-blocking 2-byte read; 0 = started */
uint8_t bsp_i2c_start_read2(uint8_t addr7);
/* fetched bytes after a completed read (index 0 = MSB) */
uint8_t bsp_i2c_last_byte(uint8_t idx);
/* poll flags: *done 1 when received, *err 1 on NACK/bus error */
void    bsp_i2c_poll_flags(uint8_t *done, uint8_t *err);
void    bsp_i2c_clear_flags(void);
void    bsp_i2c_abort(void);

#endif /* BSP_I2C_H */
