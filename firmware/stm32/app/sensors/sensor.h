/**
 * sensor.h — unified sensor driver interface and sample model.
 *
 * Basis: DATA_SCHEMA v1.2 §2/§3 (metric registry, status semantics),
 * UART_PROTOCOL v1.2 §4.1/§4.6.
 *
 * Status rules (frozen):
 *  - ok          : read succeeded and every metric is within the registry
 *                  range (error_code 0 or omitted);
 *  - error       : read failed or value invalid; error_code != 0; the
 *                  sample carries NO values (never fake zeros);
 *  - unavailable : sensor not configured / not attached (error_code 2003).
 * A sensor-level status applies to ALL of its metrics (driver-side duty).
 */
#ifndef SENSOR_H
#define SENSOR_H

#include <stdint.h>

/* DATA_SCHEMA §5 error codes used by drivers */
#define SENSOR_ERR_OK                0
#define SENSOR_ERR_READ_FAILED       2001
#define SENSOR_ERR_VALUE_OUT_OF_RANGE 2002
#define SENSOR_ERR_UNAVAILABLE       2003

typedef enum {
    SENSOR_ST_OK = 0,
    SENSOR_ST_ERROR,
    SENSOR_ST_UNAVAILABLE,
} sensor_status_t;

typedef struct {
    const char      *id;             /* APP_SENSOR_ID_*              */
    const char      *type;           /* registry string, e.g. "DHT22" */
    sensor_status_t  status;
    int32_t          error_code;
    const char      *error_message;  /* printable ASCII, may be NULL  */
    /* metric values in 0.1 units, valid only when status == ok */
    uint8_t          has_temp;
    int32_t          temp_c_t;
    uint8_t          has_hum;
    int32_t           hum_rh_t;
    uint8_t          has_lux;
    int32_t          lux_t;
} sensor_sample_t;

typedef struct {
    const char *id;
    const char *type;
    /* init: 0 = present and configured, non-zero = unavailable */
    uint8_t (*init)(uint32_t now);
    /* kick: begin one measurement (non-blocking). */
    void    (*kick)(uint32_t now);
    /* poll: 0 = still running, 1 = done (`out` filled). */
    uint8_t (*poll)(uint32_t now, sensor_sample_t *out);
    /* deadline passed: fill `out` with an honest error state. */
    void    (*force_timeout)(uint32_t now, sensor_sample_t *out);
} sensor_driver_t;

const char *sensor_status_str(sensor_status_t s);

#endif /* SENSOR_H */
