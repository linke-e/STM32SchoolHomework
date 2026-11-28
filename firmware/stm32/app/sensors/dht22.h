/**
 * dht22.h — DHT22 sensor driver (temperature_c / humidity_rh).
 */
#ifndef DHT22_H
#define DHT22_H

#include "sensor.h"

extern const sensor_driver_t dht22_driver;

/* blocking boot-time probe (used before the main loop starts); returns 0 ok */
uint8_t dht22_probe_blocking(sensor_sample_t *out);

#endif /* DHT22_H */
