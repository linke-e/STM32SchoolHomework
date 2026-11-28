/**
 * json_lite.h — bounded minimal JSON reader for UART payloads.
 *
 * Purpose-built for the COMMAND payload (UART_PROTOCOL v1.2 §4.4/§5):
 *  - full-document validation: top-level object, RFC 8259 number grammar
 *    (NaN/Infinity therefore fail), strict UTF-8 strings, depth cap;
 *  - integer-literal enforcement (§5): uint32 fields must match
 *    ^-?[0-9]+$ without '.', 'e'/'E' — `1.0`, `1e3`, `true`, `"1"` are
 *    type errors;
 *  - exact key-set matching for `parameters` (MQTT_PROTOCOL §8, J5);
 *  - escape decoding (\uXXXX incl. surrogate pairs) into caller buffers;
 *  - no heap, no recursion beyond a small constant depth cap.
 *
 * Duplicate keys: first occurrence wins (§5 leaves receiver behaviour
 * open; documented as implementation decision D-2).
 */
#ifndef JSON_LITE_H
#define JSON_LITE_H

#include <stdint.h>

typedef struct {
    const uint8_t *s;    /* document start */
    uint16_t len;        /* document length */
    uint16_t pos;        /* cursor (valid within s..s+len) */
} jl_t;

typedef enum {
    JL_OK = 0,
    JL_ERR_SYNTAX,     /* malformed JSON / not an object */
    JL_ERR_UTF8,       /* invalid UTF-8 sequence */
    JL_ERR_DEPTH,      /* nesting exceeds the fixed cap */
    JL_ERR_NOTFOUND,   /* key lookup: absent */
    JL_ERR_TYPE,       /* value type mismatch / non-integer literal */
    JL_ERR_RANGE,      /* integer does not fit uint32 */
    JL_ERR_KEYSET,     /* key set is not exactly the expected one */
    JL_ERR_NOSPACE,    /* decoded string exceeds caller buffer */
} jl_err_t;

#define JL_DEPTH_MAX 8u

/* Full validation of a payload: must be a JSON object, well-formed,
 * valid UTF-8 inside strings, depth <= JL_DEPTH_MAX. */
jl_err_t jl_validate(const uint8_t *s, uint16_t len);

/* Whole-document cursor helper: {s, len, pos=0}. */
void jl_doc(jl_t *j, const uint8_t *s, uint16_t len);

/* Find `key` in the object whose '{' is at obj->pos (works for nested
 * objects, e.g. `parameters`). On JL_OK `val` points at the value.
 * First occurrence wins (duplicate keys: D-2). */
jl_err_t jl_find_key(const jl_t *obj, const char *key, jl_t *val);

/* Decode a JSON string value into out (escapes resolved, UTF-8 checked).
 * Returns JL_OK with *out_len set, or JL_ERR_TYPE if not a string. */
jl_err_t jl_get_string(const jl_t *val, uint8_t *out, uint16_t cap, uint16_t *out_len);

/* Read a value that must be a JSON integer literal fitting uint32
 * (UART/DATA_SCHEMA §5: 1.0/1e3/true/"1" are type errors). */
jl_err_t jl_get_uint32(const jl_t *val, uint32_t *out);

/* Verify the object at `val` has EXACTLY the given NUL-terminated keys,
 * each once (missing or extra keys fail — MQTT_PROTOCOL §8). */
jl_err_t jl_key_set_exact(const jl_t *val, const char *const *keys, uint8_t n);

/* DATA_SCHEMA §1 ID format: ^[a-z0-9_][a-z0-9_-]{0,31}$, exact match. */
uint8_t jl_id_format_ok(const uint8_t *s, uint16_t len);

#endif /* JSON_LITE_H */
