/**
 * harness.c — SIMULATED frame-layer test harness (host build).
 *
 * Text protocol on stdin, one case at a time:
 *   CAP <n>          create link with ring capacity n (64..1024, pow2)
 *   FEED <hex> <ms>  push bytes through the ISR entry, then service at ms
 *   TICK <ms>        uart_link_service(ms) with no new bytes
 *   RINGPUSH <hex>   ISR-side pushes without service (models a stalled
 *                    consumer; may open an overflow episode)
 *   DRAIN <ms>       uart_link_service(ms)
 *   HEXNOTATION: "AA 55 01 ..." (spaces optional)
 *   END              report results for the case
 *   # ...            comment line
 *
 * Output per case (machine-readable, one line each):
 *   EVENTS <comma list>          ordered decoder events
 *   FRAMES <type:seq list>       frames accepted by the dispatcher
 *   PAYLOAD_OK <n>               frames whose payload passed validation
 *   COUNTERS <crc> <len> <unk> <drop> <bo>
 *   RING_LOST <n>                bytes dropped by the ring (drop-newest)
 *   RING_OVERFLOW <n>            overflow episodes (== protocol
 *                                buffer_overflow attribution, §6.2)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../app/app_config.h"
#include "../app/protocol/frame_decoder.h"
#include "../app/protocol/diag.h"
#include "../app/protocol/json_lite.h"
#include "../app/protocol/crc16.h"
#include "../app/bsp/uart_link.h"

extern void (*ulink_trace_cb)(uint32_t rd_abs, uint32_t wr_abs, uint8_t state, uint8_t event);
static void harness_trace(uint32_t rd, uint32_t wr, uint8_t st, uint8_t ev);

#include "../app/bsp/uart_txq.h"
#include "../app/protocol/frame_encoder.h"
#include "../app/commands/command_handler.h"

static diag_counters_t diag;
static long frames_n = 0;
static long payload_ok_n = 0;
static int pvalid_enabled = 1;   /* mirrors TV-FRAME-008 parser_config */
static int trace_on = 0;
static int cmd_on = 0;           /* route COMMAND frames to the real handler */
static long ring_lost_total = 0;
static long ring_overflow_total = 0;

/* frames recorded as (type, seq, payload validated?) */
#define MAXREC 64
static struct { int type; unsigned seq; int pok; } rec[MAXREC];
static int rec_n = 0;

static uint8_t dispatch_rec(const fdec_t *f, uint32_t at_ms);

/* top-level dispatch: COMMAND frames may go to the product handler
 * (its RESPONSE / DEVICE_INFO / SENSOR_STATUS frames are captured by the
 * stub TX queue and reported at END) */
static uint8_t dispatch(const fdec_t *f, uint32_t at_ms)
{
    if (cmd_on && f->msg_type == 0x10u) {
        uint8_t consumed = cmd_handle_command(f->payload_buf, f->payload_len,
                                              at_ms, &diag);
        if (consumed == 0u) {
            return 0;   /* handler rejected: dropped_frames++ at caller */
        }
    }
    return dispatch_rec(f, at_ms);
}

static void reset_all(int capacity)
{
    memset(&diag, 0, sizeof(diag));
    frames_n = 0;
    payload_ok_n = 0;
    rec_n = 0;
    cmd_on = 0;
    utx_init();
    /* ring_lost/overflow accumulate in the link instance; recreate it */
    uart_link_init_ex(&diag, dispatch, (uint16_t)capacity);
    g_ulink.rx_dropped = 0;
    g_ulink.overflow_active = 0;
}

/* recording dispatcher: COMMAND-shaped frames get JSON validation; every valid
 * frame is recorded (type:seq) — mirrors the product dispatch path */
static uint8_t dispatch_rec(const fdec_t *f, uint32_t at_ms)
{
    (void)at_ms;
    /* empty payload is not a JSON object (TV-FRAME-009); jl_validate
     * enforces object-ness + UTF-8 + RFC number grammar (NaN fails) */
    uint8_t pok = 0;
    if (pvalid_enabled == 0) {
        pok = 1;    /* frame-layer view: no payload validation */
    } else {
        /* empty payload is not a JSON object (TV-FRAME-009); jl_validate
         * enforces object-ness + UTF-8 + RFC number grammar (NaN fails) */
        pok = (f->payload_len != 0u &&
               jl_validate(f->payload_buf, f->payload_len) == JL_OK) ? 1u : 0u;
    }
    if (pok == 0u) {
        return 0;   /* rejected at payload validation: not a delivered frame */
    }
    if (rec_n < MAXREC) {
        rec[rec_n].type = f->msg_type;
        rec[rec_n].seq = f->frame_seq;
        rec[rec_n].pok = 1;
        rec_n++;
    }
    frames_n++;
    payload_ok_n++;
    return 1;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_hex(const char *s, uint8_t *out, int cap)
{
    int hi = -1, n = 0;
    while (*s) {
        int v = hexval(*s);
        if (v >= 0) {
            if (hi < 0) hi = v;
            else {
                if (n < cap) out[n] = (uint8_t)((hi << 4) | v);
                n++;
                hi = -1;
            }
        }
        s++;
    }
    return n;
}

static void harness_trace(uint32_t rd, uint32_t wr, uint8_t st, uint8_t ev)
{
    fprintf(stderr, "TRACE rd=%lu wr=%lu ev=%u\n",
            (unsigned long)rd, (unsigned long)wr, (unsigned)ev);
}

static const char *ev_name(fdec_event_t e)
{
    switch (e) {
    case FDEC_EV_FRAME:         return "frame";
    case FDEC_EV_CRC_ERROR:     return "crc_error";
    case FDEC_EV_LENGTH_ERROR:  return "length_error";
    case FDEC_EV_VERSION_ERROR: return "version_error";
    case FDEC_EV_UNKNOWN_TYPE:  return "unknown_type";
    case FDEC_EV_PAYLOAD_BAD:   return "payload_bad";
    case FDEC_EV_TIMEOUT_DROP:  return "timeout_drop";
    default:                    return "none";
    }
}

#define LINEBUF 4096
static char line[LINEBUF];
static uint8_t bytes[8192];

int main(void)
{
    char evbuf[2048];
    evbuf[0] = 0;

    while (fgets(line, sizeof(line), stdin)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;

        if (strncmp(line, "TRACE ", 6) == 0) {
            trace_on = atoi(line + 6);
            ulink_trace_cb = trace_on ? harness_trace : 0;
            continue;
        }
        if (strncmp(line, "SNAP", 4) == 0) {
            /* mid-case snapshot: frames accepted so far + counters */
            int i;
            char frbuf[256];
            frbuf[0] = 0;
            for (i = 0; i < rec_n; i++) {
                char item[32];
                sprintf(item, "%s%u:%u", i ? "," : "", (unsigned)rec[i].type,
                        (unsigned)rec[i].seq);
                strcat(frbuf, item);
            }
            printf("SNAP frames=%s counters=%lu %lu %lu %lu %lu",
                   frbuf[0] ? frbuf : "-",
                   (unsigned long)diag.crc_errors,
                   (unsigned long)diag.length_errors,
                   (unsigned long)diag.unknown_type,
                   (unsigned long)diag.dropped_frames,
                   (unsigned long)diag.buffer_overflow);
            printf("\n");
            fflush(stdout);
            evbuf[0] = 0;   /* phase boundary: EVENTS at END covers only
                             * the post-SNAP segment */
            continue;
        }
        if (strncmp(line, "PVALID ", 7) == 0) {
            pvalid_enabled = atoi(line + 7);
            continue;
        }
        if (strncmp(line, "CMDDISPATCH ", 12) == 0) {
            cmd_on = atoi(line + 12);
            continue;
        }
        if (strncmp(line, "CMDJSON ", 8) == 0) {
            /* CMDJSON <payload_json> <ms>: wrap the JSON in a COMMAND
             * frame via the real encoder and feed it through the ISR entry */
            char *last_sp = strrchr(line, ' ');
            double ms;
            static uint8_t cframe[600];
            uint16_t clen;
            int i;
            *last_sp = 0;
            ms = strtod(last_sp + 1, NULL);
            if (ms > (double)(long)ms) ms = (double)((long)ms + 1);
            if (ms < 0) ms = 0;
            clen = frame_encode_ex(0x10u, 0u, 0x00u,
                                   (const uint8_t *)line + 8,
                                   (uint16_t)strlen(line + 8),
                                   cframe, (uint16_t)sizeof(cframe));
            if (clen == 0u) {
                printf("CMDJSON encode failed\n");
                fflush(stdout);
                continue;
            }
            for (i = 0; i < (int)clen; i++) {
                uart_link_rx_isr_byte(cframe[i]);
            }
            {
                fdec_event_t evs[256];
                uint8_t ev_n = 0;
                uart_link_service((uint32_t)ms, evs,
                                  (uint16_t)(sizeof(evs)/sizeof(evs[0])), &ev_n);
                for (i = 0; i < ev_n; i++) {
                    size_t len = strlen(evbuf);
                    if (evbuf[0] != 0) { evbuf[len] = ','; evbuf[len + 1] = 0; }
                    strcat(evbuf, ev_name(evs[i]));
                }
            }
            ring_lost_total += g_ulink.rx_dropped;
            g_ulink.rx_dropped = 0;
            continue;
        }
        if (strncmp(line, "CRCSELFTEST", 11) == 0) {
            static const uint8_t check9[] = { '1','2','3','4','5','6','7','8','9' };
            uint16_t c = crc16_modbus(check9, 9);
            int st = crc16_selftest();
            printf("CRC_123456789 0x%04X\n", (unsigned)c);
            printf("CRC_SELFTEST %d\n", st);
            fflush(stdout);
            continue;
        }
        if (strncmp(line, "CAP ", 4) == 0) {
            int cap = atoi(line + 4);
            reset_all(cap);
            ring_lost_total = 0;
            ring_overflow_total = 0;
        } else if (strncmp(line, "RINGPUSH ", 9) == 0) {
            /* ISR-side pushes only: NO service, NO timestamp (mirrors the
             * vector ring_push / ring_push_ref ops; the DRAIN op services) */
            int n = parse_hex(line + 9, bytes, (int)sizeof(bytes));
            int i;
            for (i = 0; i < n; i++) {
                uart_link_rx_isr_byte(bytes[i]);
            }
            ring_lost_total += g_ulink.rx_dropped;
            g_ulink.rx_dropped = 0;
        } else if (strncmp(line, "FEED ", 5) == 0) {
            /* FEED <hex> <ms>: push through the ISR entry, then service */
            char *last_sp = strrchr(line, ' ');
            double ms;
            fdec_event_t evs[256];
            uint8_t ev_n = 0;
            int n, i;
            *last_sp = 0;
            ms = strtod(last_sp + 1, NULL);
            if (ms > (double)(long)ms) ms = (double)((long)ms + 1);
            if (ms < 0) ms = 0;
            n = parse_hex(line + 5, bytes, (int)sizeof(bytes));
            for (i = 0; i < n; i++) {
                uart_link_rx_isr_byte(bytes[i]);
            }
            uart_link_service((uint32_t)ms, evs,
                              (uint16_t)(sizeof(evs)/sizeof(evs[0])), &ev_n);
            for (i = 0; i < ev_n; i++) {
                size_t len = strlen(evbuf);
                if (evbuf[0] != 0) { evbuf[len] = ','; evbuf[len + 1] = 0; }
                strcat(evbuf, ev_name(evs[i]));
            }
            ring_lost_total += g_ulink.rx_dropped;
            g_ulink.rx_dropped = 0;
        } else if (strncmp(line, "TICK ", 5) == 0 || strncmp(line, "DRAIN ", 6) == 0) {
            /* service at the given timestamp, no new bytes */
            const char *arg = strchr(line, ' ');
            double ms;
            fdec_event_t evs[256];
            uint8_t ev_n = 0;
            int i;
            ms = strtod(arg + 1, NULL);
            if (ms > (double)(long)ms) ms = (double)((long)ms + 1);
            if (ms < 0) ms = 0;
            uart_link_service((uint32_t)ms, evs,
                              (uint16_t)(sizeof(evs)/sizeof(evs[0])), &ev_n);
            for (i = 0; i < ev_n; i++) {
                size_t len = strlen(evbuf);
                if (evbuf[0] != 0) { evbuf[len] = ','; evbuf[len + 1] = 0; }
                strcat(evbuf, ev_name(evs[i]));
            }
            ring_lost_total += g_ulink.rx_dropped;
            g_ulink.rx_dropped = 0;
        } else if (strncmp(line, "END", 3) == 0) {
            int i;
            char frbuf[512];
            frbuf[0] = 0;
            for (i = 0; i < rec_n; i++) {
                char item[32];
                sprintf(item, "%s%u:%u", i ? "," : "", (unsigned)rec[i].type,
                        (unsigned)rec[i].seq);
                strcat(frbuf, item);
            }
            printf("EVENTS %s\n", evbuf[0] ? evbuf : "-");
            printf("FRAMES %s\n", frbuf[0] ? frbuf : "-");
            printf("PAYLOAD_OK %ld\n", payload_ok_n);
            printf("COUNTERS %lu %lu %lu %lu %lu\n",
                   (unsigned long)diag.crc_errors,
                   (unsigned long)diag.length_errors,
                   (unsigned long)diag.unknown_type,
                   (unsigned long)diag.dropped_frames,
                   (unsigned long)diag.buffer_overflow);
            printf("RING_LOST %ld\n", ring_lost_total);
            printf("RING_OVERFLOW %ld\n", ring_overflow_total);
            /* frames produced by the product side (captured TX queue) */
            {
                extern int stub_tx_count(void);
                extern const uint8_t *stub_tx_frame(int i);
                extern uint16_t stub_tx_len(int i);
                int n = stub_tx_count();
                int k;
                printf("TXN %d\n", n);
                for (k = 0; k < n; k++) {
                    const uint8_t *f = stub_tx_frame(k);
                    uint16_t L = stub_tx_len(k);
                    uint16_t plen = (uint16_t)(f[7] | ((uint16_t)f[8] << 8));
                    printf("TX %d type=%u seq=%u payload=", k, (unsigned)f[3],
                           (unsigned)(f[5] | ((uint16_t)f[6] << 8)));
                    {
                        uint16_t j;
                        for (j = 0; j < plen && (9u + j) < L; j++) {
                            printf("%02X", f[9 + j]);
                        }
                    }
                    printf("\n");
                }
            }
            fflush(stdout);
            evbuf[0] = 0;
        }
    }
    return 0;
}
