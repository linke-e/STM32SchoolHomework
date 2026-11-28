/**
 * sensor.c — shared helpers for sensor drivers.
 */
#include "sensor.h"

const char *sensor_status_str(sensor_status_t s)
{
    switch (s) {
    case SENSOR_ST_OK:           return "ok";
    case SENSOR_ST_ERROR:        return "error";
    case SENSOR_ST_UNAVAILABLE:  return "unavailable";
    default:                     return "error";
    }
}
