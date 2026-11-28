/**
 * json_lite.c — bounded minimal JSON reader (see header for contract).
 */
#include "json_lite.h"
#include "utf8_check.h"

/* ------------------------------------------------------------------ */
/* low-level scanning                                                  */
/* ------------------------------------------------------------------ */

static uint16_t skip_ws(const jl_t *j, uint16_t p)
{
    while (p < j->len) {
        uint8_t c = j->s[p];
        if (c == 0x20u || c == 0x09u || c == 0x0Au || c == 0x0Du) {
            p++;
        } else {
            break;
        }
    }
    return p;
}

static uint8_t hex_val(uint8_t c)
{
    if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
    if (c >= 'a' && c <= 'f') return (uint8_t)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (uint8_t)(c - 'A' + 10);
    return 0xFFu;
}

/* Scan a raw JSON string starting at s[pos]=='"'. On success *end points
 * one past the closing quote; q_lo and q_hi delimit the raw content. */
static jl_err_t scan_string(const jl_t *j, uint16_t pos, uint16_t *q_lo,
                            uint16_t *q_hi, uint16_t *end)
{
    uint16_t p = pos;

    if (p >= j->len || j->s[p] != '"') {
        return JL_ERR_SYNTAX;
    }
    p++;
    *q_lo = p;
    while (p < j->len) {
        uint8_t c = j->s[p];
        if (c == '"') {
            *q_hi = p;
            *end = (uint16_t)(p + 1u);
            return JL_OK;
        }
        if (c < 0x20u) {
            return JL_ERR_SYNTAX;       /* raw control char (incl. NUL) */
        }
        if (c == '\\') {
            uint8_t e;
            p++;
            if (p >= j->len) return JL_ERR_SYNTAX;
            e = j->s[p];
            if (e == '"' || e == '\\' || e == '/' ||
                e == 'b' || e == 'f' || e == 'n' || e == 'r' || e == 't') {
                p++;
            } else if (e == 'u') {
                uint8_t k;
                p++;
                for (k = 0; k < 4u; k++) {
                    if (p >= j->len || hex_val(j->s[p]) == 0xFFu) {
                        return JL_ERR_SYNTAX;
                    }
                    p++;
                }
            } else {
                return JL_ERR_SYNTAX;
            }
        } else {
            p++;
        }
    }
    return JL_ERR_SYNTAX;
}

static jl_err_t check_string_utf8(const jl_t *j, uint16_t q_lo, uint16_t q_hi)
{
    if (!utf8_valid(j->s + q_lo, (uint16_t)(q_hi - q_lo))) {
        return JL_ERR_UTF8;
    }
    return JL_OK;
}

/* Skip one value at s[pos]; *end receives one-past-the-end. */
static jl_err_t skip_value(const jl_t *j, uint16_t pos, uint16_t *end,
                           uint8_t depth)
{
    uint16_t p;
    uint8_t c;

    p = skip_ws(j, pos);
    if (p >= j->len) return JL_ERR_SYNTAX;
    c = j->s[p];

    if (c == '"') {
        uint16_t lo, hi, e;
        jl_err_t r = scan_string(j, p, &lo, &hi, &e);
        if (r != JL_OK) return r;
        r = check_string_utf8(j, lo, hi);
        if (r != JL_OK) return r;
        *end = e;
        return JL_OK;
    }
    if (c == '{' || c == '[') {
        uint16_t cur;
        uint8_t closer = (c == '{') ? '}' : ']';
        if (depth >= JL_DEPTH_MAX) return JL_ERR_DEPTH;
        cur = (uint16_t)(p + 1u);
        cur = skip_ws(j, cur);
        if (cur < j->len && j->s[cur] == closer) {
            *end = (uint16_t)(cur + 1u);
            return JL_OK;
        }
        for (;;) {
            uint16_t val_end;
            if (c == '{') {
                uint16_t lo, hi, e;
                jl_err_t r;
                cur = skip_ws(j, cur);
                r = scan_string(j, cur, &lo, &hi, &e);
                if (r != JL_OK) return r;
                r = check_string_utf8(j, lo, hi);
                if (r != JL_OK) return r;
                cur = skip_ws(j, e);
                if (cur >= j->len || j->s[cur] != ':') return JL_ERR_SYNTAX;
                cur = (uint16_t)(cur + 1u);
            }
            cur = skip_ws(j, cur);
            {
                jl_err_t r = skip_value(j, cur, &val_end, (uint8_t)(depth + 1u));
                if (r != JL_OK) return r;
            }
            cur = skip_ws(j, val_end);
            if (cur >= j->len) return JL_ERR_SYNTAX;
            if (j->s[cur] == ',') {
                cur = (uint16_t)(cur + 1u);
                continue;
            }
            if (j->s[cur] == closer) {
                *end = (uint16_t)(cur + 1u);
                return JL_OK;
            }
            return JL_ERR_SYNTAX;
        }
    }
    if (c == 't') {     /* true */
        if (p + 4u <= j->len &&
            j->s[p + 1u] == 'r' && j->s[p + 2u] == 'u' && j->s[p + 3u] == 'e') {
            *end = (uint16_t)(p + 4u);
            return JL_OK;
        }
        return JL_ERR_SYNTAX;
    }
    if (c == 'f') {     /* false */
        if (p + 5u <= j->len &&
            j->s[p + 1u] == 'a' && j->s[p + 2u] == 'l' &&
            j->s[p + 3u] == 's' && j->s[p + 4u] == 'e') {
            *end = (uint16_t)(p + 5u);
            return JL_OK;
        }
        return JL_ERR_SYNTAX;
    }
    if (c == 'n') {     /* null */
        if (p + 4u <= j->len &&
            j->s[p + 1u] == 'u' && j->s[p + 2u] == 'l' && j->s[p + 3u] == 'l') {
            *end = (uint16_t)(p + 4u);
            return JL_OK;
        }
        return JL_ERR_SYNTAX;
    }
    /* number: RFC 8259 grammar; NaN/Infinity do not match */
    {
        uint16_t q = p;
        if (j->s[q] == '-') q++;
        if (q >= j->len) return JL_ERR_SYNTAX;
        if (j->s[q] == '0') {
            q++;
        } else if (j->s[q] >= '1' && j->s[q] <= '9') {
            while (q < j->len && j->s[q] >= '0' && j->s[q] <= '9') q++;
        } else {
            return JL_ERR_SYNTAX;
        }
        if (q < j->len && j->s[q] == '.') {
            q++;
            if (q >= j->len || j->s[q] < '0' || j->s[q] > '9') return JL_ERR_SYNTAX;
            while (q < j->len && j->s[q] >= '0' && j->s[q] <= '9') q++;
        }
        if (q < j->len && (j->s[q] == 'e' || j->s[q] == 'E')) {
            q++;
            if (q < j->len && (j->s[q] == '+' || j->s[q] == '-')) q++;
            if (q >= j->len || j->s[q] < '0' || j->s[q] > '9') return JL_ERR_SYNTAX;
            while (q < j->len && j->s[q] >= '0' && j->s[q] <= '9') q++;
        }
        *end = q;
        return JL_OK;
    }
}

/* Object entry iteration: *cursor starts at pos after '{' (skipped ws).
 * Returns JL_OK and fills key/val cursors, updates *cursor past the entry
 * (pointing at ',' or '}'), JL_ERR_SYNTAX on malformed structure. */
static jl_err_t obj_next(const jl_t *j, uint16_t *cursor, uint16_t *k_lo,
                         uint16_t *k_hi, jl_t *val, uint8_t *done)
{
    uint16_t p = skip_ws(j, *cursor);
    uint16_t lo, hi, e, vend;

    if (p >= j->len) return JL_ERR_SYNTAX;
    if (j->s[p] == '}') {
        *done = 1;
        return JL_OK;
    }
    if (j->s[p] != '"') return JL_ERR_SYNTAX;
    {
        jl_err_t r = scan_string(j, p, &lo, &hi, &e);
        if (r != JL_OK) return r;
        r = check_string_utf8(j, lo, hi);
        if (r != JL_OK) return r;
    }
    p = skip_ws(j, e);
    if (p >= j->len || j->s[p] != ':') return JL_ERR_SYNTAX;
    {
        jl_err_t r = skip_value(j, (uint16_t)(p + 1u), &vend, 1u);
        if (r != JL_OK) return r;
    }
    *k_lo = lo;
    *k_hi = hi;
    val->s = j->s;
    val->len = j->len;
    val->pos = skip_ws(j, (uint16_t)(p + 1u));
    p = skip_ws(j, vend);
    *cursor = p;
    *done = 0;
    return JL_OK;
}

/* ------------------------------------------------------------------ */
/* public API                                                          */
/* ------------------------------------------------------------------ */

jl_err_t jl_validate(const uint8_t *s, uint16_t len)
{
    jl_t j;
    uint16_t cur, lo, hi;
    jl_t val;
    uint8_t first = 1;
    jl_err_t r;

    j.s = s;
    j.len = len;
    j.pos = 0;

    cur = skip_ws(&j, 0);
    if (cur >= len || s[cur] != '{') return JL_ERR_SYNTAX;
    cur = (uint16_t)(cur + 1u);

    for (;;) {
        uint8_t done;
        uint16_t p = skip_ws(&j, cur);
        if (p < len && s[p] == '}' && first) {
            return JL_OK;               /* empty object is valid */
        }
        first = 0;
        r = obj_next(&j, &cur, &lo, &hi, &val, &done);
        if (r != JL_OK) return r;
        if (done) return JL_OK;
        p = skip_ws(&j, cur);
        if (p >= len) return JL_ERR_SYNTAX;
        if (s[p] == ',') {
            cur = (uint16_t)(p + 1u);
            continue;
        }
        if (s[p] == '}') {
            return JL_OK;
        }
        return JL_ERR_SYNTAX;
    }
}

void jl_doc(jl_t *j, const uint8_t *s, uint16_t len)
{
    j->s = s;
    j->len = len;
    j->pos = 0;
}

jl_err_t jl_find_key(const jl_t *obj, const char *key, jl_t *val)
{
    jl_t j;
    uint16_t cur, k_lo, k_hi;
    jl_t v;
    uint16_t klen = 0;
    jl_err_t r;

    while (key[klen] != 0) klen++;

    j.s = obj->s;
    j.len = obj->len;
    cur = skip_ws(&j, obj->pos);
    if (cur >= obj->len || obj->s[cur] != '{') return JL_ERR_SYNTAX;
    cur = (uint16_t)(cur + 1u);

    for (;;) {
        uint8_t done;
        r = obj_next(&j, &cur, &k_lo, &k_hi, &v, &done);
        if (r != JL_OK) return r;
        if (done) return JL_ERR_NOTFOUND;
        if ((uint16_t)(k_hi - k_lo) == klen) {
            uint16_t i;
            uint8_t eq = 1;
            for (i = 0; i < klen; i++) {
                if (obj->s[k_lo + i] != (uint8_t)key[i]) { eq = 0; break; }
            }
            if (eq) {
                *val = v;
                return JL_OK;
            }
        }
        {
            uint16_t p = skip_ws(&j, cur);
            if (p >= obj->len) return JL_ERR_SYNTAX;
            if (obj->s[p] == ',') { cur = (uint16_t)(p + 1u); continue; }
            if (obj->s[p] == '}') return JL_ERR_NOTFOUND;
            return JL_ERR_SYNTAX;
        }
    }
}

jl_err_t jl_get_string(const jl_t *val, uint8_t *out, uint16_t cap, uint16_t *out_len)
{
    uint16_t p, lo, hi, e;
    jl_err_t r;
    uint16_t o = 0;

    p = skip_ws(val, val->pos);
    if (p >= val->len || val->s[p] != '"') return JL_ERR_TYPE;
    r = scan_string(val, p, &lo, &hi, &e);
    if (r != JL_OK) return r;

    p = lo;
    while (p < hi) {
        uint8_t c = val->s[p];
        if (c != '\\') {
            if (o >= cap) return JL_ERR_NOSPACE;
            out[o++] = c;
            p++;
        } else {
            uint8_t e1 = val->s[p + 1u];
            p += 2u;
            switch (e1) {
            case '"':  if (o >= cap) return JL_ERR_NOSPACE; out[o++] = '"';  break;
            case '\\': if (o >= cap) return JL_ERR_NOSPACE; out[o++] = '\\'; break;
            case '/':  if (o >= cap) return JL_ERR_NOSPACE; out[o++] = '/';  break;
            case 'b':  if (o >= cap) return JL_ERR_NOSPACE; out[o++] = '\b'; break;
            case 'f':  if (o >= cap) return JL_ERR_NOSPACE; out[o++] = '\f'; break;
            case 'n':  if (o >= cap) return JL_ERR_NOSPACE; out[o++] = '\n'; break;
            case 'r':  if (o >= cap) return JL_ERR_NOSPACE; out[o++] = '\r'; break;
            case 't':  if (o >= cap) return JL_ERR_NOSPACE; out[o++] = '\t'; break;
            case 'u': {
                uint32_t cp = 0;
                uint8_t k;
                for (k = 0; k < 4u; k++) {
                    uint8_t h = hex_val(val->s[p + k]);
                    if (h == 0xFFu) return JL_ERR_SYNTAX;
                    cp = (cp << 4) | h;
                }
                p += 4u;
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    /* high surrogate: require \uDC00..\uDFFF next */
                    if (p + 6u <= hi + 1u && val->s[p] == '\\' && val->s[p + 1u] == 'u') {
                        uint32_t lo2 = 0;
                        for (k = 0; k < 4u; k++) {
                            uint8_t h = hex_val(val->s[p + 2u + k]);
                            if (h == 0xFFu) return JL_ERR_SYNTAX;
                            lo2 = (lo2 << 4) | h;
                        }
                        if (lo2 >= 0xDC00u && lo2 <= 0xDFFFu) {
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo2 - 0xDC00u);
                            p += 6u;
                        } else {
                            return JL_ERR_SYNTAX;
                        }
                    } else {
                        return JL_ERR_SYNTAX;
                    }
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    return JL_ERR_SYNTAX;   /* lone low surrogate */
                }
                /* encode UTF-8 */
                if (cp < 0x80u) {
                    if (o >= cap) return JL_ERR_NOSPACE;
                    out[o++] = (uint8_t)cp;
                } else if (cp < 0x800u) {
                    if (o + 2u > cap) return JL_ERR_NOSPACE;
                    out[o++] = (uint8_t)(0xC0u | (cp >> 6));
                    out[o++] = (uint8_t)(0x80u | (cp & 0x3Fu));
                } else if (cp < 0x10000u) {
                    if (o + 3u > cap) return JL_ERR_NOSPACE;
                    out[o++] = (uint8_t)(0xE0u | (cp >> 12));
                    out[o++] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
                    out[o++] = (uint8_t)(0x80u | (cp & 0x3Fu));
                } else {
                    if (o + 4u > cap) return JL_ERR_NOSPACE;
                    out[o++] = (uint8_t)(0xF0u | (cp >> 18));
                    out[o++] = (uint8_t)(0x80u | ((cp >> 12) & 0x3Fu));
                    out[o++] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
                    out[o++] = (uint8_t)(0x80u | (cp & 0x3Fu));
                }
                break;
            }
            default:
                return JL_ERR_SYNTAX;
            }
        }
    }
    *out_len = o;
    return JL_OK;
}

jl_err_t jl_get_uint32(const jl_t *val, uint32_t *out)
{
    uint16_t p = skip_ws(val, val->pos);
    uint8_t neg = 0;
    uint64_t acc = 0;
    uint16_t digits = 0;

    if (p >= val->len) return JL_ERR_TYPE;
    if (val->s[p] == '-') { neg = 1; p++; }
    if (p >= val->len || val->s[p] < '0' || val->s[p] > '9') return JL_ERR_TYPE;

    while (p < val->len && val->s[p] >= '0' && val->s[p] <= '9') {
        acc = acc * 10u + (uint64_t)(val->s[p] - '0');
        if (acc > 0x100000000ULL) return JL_ERR_RANGE;
        p++;
        digits++;
    }
    /* integer literal only (UART/DATA_SCHEMA §5): reject frac/exp */
    if (p < val->len && (val->s[p] == '.' || val->s[p] == 'e' || val->s[p] == 'E')) {
        return JL_ERR_TYPE;
    }
    if (neg) return JL_ERR_TYPE;    /* uint32 domain */
    if (acc > 0xFFFFFFFFULL) return JL_ERR_RANGE;
    *out = (uint32_t)acc;
    return JL_OK;
}

jl_err_t jl_key_set_exact(const jl_t *val, const char *const *keys, uint8_t n)
{
    jl_t j;
    uint16_t cur, k_lo, k_hi;
    jl_t v;
    uint8_t seen[8];    /* whitelist size is 1 in practice; cap 8 keys */
    uint8_t count = 0;
    uint8_t i;
    jl_err_t r;

    if (n > 8u) return JL_ERR_KEYSET;
    for (i = 0; i < n; i++) seen[i] = 0;

    j.s = val->s;
    j.len = val->len;
    cur = skip_ws(&j, val->pos);
    if (cur >= val->len || val->s[cur] != '{') return JL_ERR_TYPE;
    cur = (uint16_t)(cur + 1u);

    for (;;) {
        uint8_t done;
        uint8_t match = 0xFFu;
        uint16_t klen;
        r = obj_next(&j, &cur, &k_lo, &k_hi, &v, &done);
        if (r != JL_OK) return r;
        if (done) break;
        klen = (uint16_t)(k_hi - k_lo);
        for (i = 0; i < n; i++) {
            uint16_t alen = 0;
            uint16_t t;
            uint8_t eq;
            while (keys[i][alen] != 0) alen++;
            if (alen != klen) continue;
            eq = 1;
            for (t = 0; t < klen; t++) {
                if (val->s[k_lo + t] != (uint8_t)keys[i][t]) { eq = 0; break; }
            }
            if (eq) { match = i; break; }
        }
        if (match == 0xFFu) return JL_ERR_KEYSET;   /* unknown key */
        if (seen[match]) return JL_ERR_KEYSET;      /* duplicate key */
        seen[match] = 1;
        count++;
        {
            uint16_t p = skip_ws(&j, cur);
            if (p >= val->len) return JL_ERR_SYNTAX;
            if (val->s[p] == ',') { cur = (uint16_t)(p + 1u); continue; }
            if (val->s[p] == '}') break;
            return JL_ERR_SYNTAX;
        }
    }
    if (count != n) return JL_ERR_KEYSET;           /* missing key(s) */
    for (i = 0; i < n; i++) {
        if (!seen[i]) return JL_ERR_KEYSET;
    }
    return JL_OK;
}

uint8_t jl_id_format_ok(const uint8_t *s, uint16_t len)
{
    uint16_t i;

    if (len < 1u || len > 32u) return 0;
    /* first char: [a-z0-9_] */
    if (!((s[0] >= 'a' && s[0] <= 'z') ||
          (s[0] >= '0' && s[0] <= '9') ||
          s[0] == '_')) return 0;
    for (i = 1; i < len; i++) {
        uint8_t c = s[i];
        if (!((c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') ||
              c == '_' || c == '-')) return 0;
    }
    return 1;
}
