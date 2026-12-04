/**
 * entry_integrity.h — sensor entry canonical-attribution self-check
 * (ADR-0007 ruling: canonical attribution is the PRIMARY path; the
 * placeholder downgrade in messages.c is the LAST-LINE defence).
 *
 * Works on the real sensor_sample_t (from sensors/sensor.h) but keeps its
 * own tiny view so the logic stays testable on the host without HAL.
 */
#ifndef ENTRY_INTEGRITY_H
#define ENTRY_INTEGRITY_H

#include <stdint.h>
#include "sensor.h"

typedef struct {
    const char *id;
    const char *type;
} entry_canon_t;

typedef void (*entry_log_fn)(const char *line);

/* Check and (if violated) rewrite in place. `slot` is the registry index
 * for the log line. Returns 1 if the entry was rewritten, 0 if clean. */
uint8_t entry_integrity_check(sensor_sample_t *s, const entry_canon_t *canon,
                              uint8_t slot, entry_log_fn log);

#endif /* ENTRY_INTEGRITY_H */
