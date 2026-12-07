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
extern const uint8_t *stub_cap_buf(void);
extern uint16_t stub_cap_len(void);
extern void stub_tx_clear(void);
#include "../app/protocol/frame_encoder.h"
#include "../app/commands/command_handler.h"
#include "../app/protocol/messages.h"
#include "../app/sensors/sensor.h"
#include "../app/sensors/entry_integrity.h"
#include "../app/sensors/sensor_manager.h"
#include "../app/app_tx.h"
#include "../app/app_stack_guard.h"

/* CR-T01-54-A-2 (REVIEW_T01-009 §3): compile the product orchestration
 * unit into this TU so its static egress call sites are reachable for
 * behavioral guarding (EGTEL/EGSTA commands below). Requires the host
 * HAL shim on the include path (/Ihost_shims in bh.bat): app_main.c
 * includes the target HAL header but uses no HAL symbols here. The
 * APP_Init startup call site itself still cannot execute on the host
 * (it dereferences the flash vector table at 0x08000000) — that site is
 * guarded by the runner's source scan (src_egress_basescan_crt0154a). */
#include "../app/app_main.c"

/* capture the last integrity log line for the runner */
static char integ_log_last[128];
void entry_log_capture(const char *l)
{
    size_t n = strlen(l);
    if (n > sizeof(integ_log_last) - 1u) n = sizeof(integ_log_last) - 1u;
    memcpy(integ_log_last, l, n);
    integ_log_last[n] = 0;
}
const char *entry_log_last(void) { return integ_log_last; }

static diag_counters_t h_diag;  /* renamed: app_main.c (same TU) owns `diag` */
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
static uint8_t h_dispatch(const fdec_t *f, uint32_t at_ms)
{
    fprintf(stderr, "DISPATCH type=%u len=%u cmd_on=%u\n",
            (unsigned)f->msg_type, (unsigned)f->payload_len,
            (unsigned)cmd_on);
    fflush(stderr);
    if (cmd_on && f->msg_type == 0x10u) {
        uint8_t consumed = cmd_handle_command(f->payload_buf, f->payload_len,
                                              at_ms, &h_diag);
        if (consumed == 0u) {
            return 0;   /* handler rejected: dropped_frames++ at caller */
        }
    }
    return dispatch_rec(f, at_ms);
}

static void reset_all(int capacity)
{
    extern void stub_tx_clear(void);
    memset(&h_diag, 0, sizeof(h_diag));
    frames_n = 0;
    payload_ok_n = 0;
    rec_n = 0;
    cmd_on = 0;
    utx_init();
    stub_tx_clear();
    /* ring_lost/overflow accumulate in the link instance; recreate it */
    uart_link_init_ex(&h_diag, h_dispatch, (uint16_t)capacity);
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

#include <windows.h>
static LONG WINAPI harness_exfilt(EXCEPTION_POINTERS *ep)
{
    fprintf(stderr,
            "SEGV: code=0x%08X addr=0x%p pc=0x%p rsi=0x%p rdi=0x%p rbx=0x%p\n",
            (unsigned)ep->ExceptionRecord->ExceptionCode,
            (void *)(uintptr_t)ep->ExceptionRecord->ExceptionInformation[1],
            (void *)(uintptr_t)ep->ContextRecord->Rip,
            (void *)(uintptr_t)ep->ContextRecord->Rsi,
            (void *)(uintptr_t)ep->ContextRecord->Rdi,
            (void *)(uintptr_t)ep->ContextRecord->Rbx);
    fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}

int main(void)
{
    SetUnhandledExceptionFilter(harness_exfilt);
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
                   (unsigned long)h_diag.crc_errors,
                   (unsigned long)h_diag.length_errors,
                   (unsigned long)h_diag.unknown_type,
                   (unsigned long)h_diag.dropped_frames,
                   (unsigned long)h_diag.buffer_overflow);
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
            fprintf(stderr, "M2 encoded clen=%u\n", (unsigned)clen);
            fflush(stderr);
            for (i = 0; i < (int)clen; i++) {
                uart_link_rx_isr_byte(cframe[i]);
            }
            fprintf(stderr, "M3 pushed\n");
            fflush(stderr);
            {
                fdec_event_t evs[256];
                uint8_t ev_n = 0;
                uart_link_service((uint32_t)ms, evs,
                                  (uint16_t)(sizeof(evs)/sizeof(evs[0])), &ev_n);
                fprintf(stderr, "M5 service done ev_n=%u\n", (unsigned)ev_n);
                fflush(stderr);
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
        if (strncmp(line, "TXBIG ", 6) == 0) {
            /* CR-T01-4 judge: push a big frame (>255 B) through the PRODUCT
             * uart_txq (compiled into this host build) and verify the DMA
             * hand-off carries every byte. Format: TXBIG <payload_len> */
            int plen = atoi(line + 6);
            static uint8_t big[600];
            uint16_t flen, cap_crc_rx, cap_crc_calc;
            uint8_t pushed;
            int i;
            if (plen < 0 || plen > 512) {
                printf("TXCAP error bad_len\n");
                fflush(stdout);
                continue;
            }
            utx_init();          /* reset queue state (also clears 'sending') */
            stub_tx_clear();
            big[0] = 0xAA; big[1] = 0x55;
            big[2] = 0x01; big[3] = 0x02; big[4] = 0x00;
            big[5] = 0x00; big[6] = 0x00;
            big[7] = (uint8_t)(plen & 0xFF);
            big[8] = (uint8_t)((plen >> 8) & 0xFF);
            for (i = 0; i < plen; i++) big[9 + i] = 'A';
            {
                uint16_t crc = crc16_modbus(big + 2, (uint16_t)(7 + plen));
                big[9 + plen] = (uint8_t)(crc & 0xFF);
                big[9 + plen + 1] = (uint8_t)((crc >> 8) & 0xFF);
            }
            flen = (uint16_t)(11 + plen);
            pushed = utx_push(big, flen);
            utx_kick();          /* product queue hands slot to stub capture */
            /* verify captured bytes: length + CRC + payload spot checks */
            cap_crc_rx = (uint16_t)(stub_cap_buf()[flen - 2] |
                                    ((uint16_t)stub_cap_buf()[flen - 1] << 8));
            cap_crc_calc = crc16_modbus(stub_cap_buf() + 2, (uint16_t)(flen - 4));
            printf("TXCAP pushed=%u cap_len=%u frame_len=%u crc_calc=0x%04X crc_rx=0x%04X first=%c last=%c\n",
                   (unsigned)pushed, (unsigned)stub_cap_len(), (unsigned)flen,
                   (unsigned)cap_crc_calc, (unsigned)cap_crc_rx,
                   (plen > 0) ? stub_cap_buf()[9] : '-',
                   (plen > 0) ? stub_cap_buf()[9 + plen - 1] : '-');
            fflush(stdout);
            continue;
        }
        if (strncmp(line, "TELDIRTY", 8) == 0) {
            /* absent/corrupt sensor entry judge (M3): a polluted sample
             * (non-registry id/type pointers, illegal enum, Flash-address
             * error_code) MUST be downgraded by the messages egress gate
             * into a §4.1-legal entry so the ESP accepts the whole frame. */
            static sensor_sample_t dirty;
            static char garbage_id[8] = {(char)1,(char)7,(char)0xDA,(char)'E',
                                         (char)1,(char)0xD1,0,0};
            static char garbage_type[3] = {0x60, 0x62, 0};
            uint16_t n;
            dirty.id = garbage_id;            /* RAM-garbage-like string */
            dirty.type = garbage_type;
            dirty.status = (sensor_status_t)3; /* illegal enum value */
            dirty.error_code = 0x08003664;     /* Flash address as code */
            dirty.error_message = "";
            dirty.has_temp = 0; dirty.has_hum = 0; dirty.has_lux = 0;
            dirty.temp_c_t = 0; dirty.hum_rh_t = 0; dirty.lux_t = 0;
            n = msg_build_telemetry((char *)g_ulink.ring, 512, 1u, 1000u,
                                    &dirty, 1);
            printf("TELDIRTY len=%u payload=", (unsigned)n);
            {
                uint16_t j;
                for (j = 0; j < n && j < 512u; j++) {
                    printf("%02X", (unsigned)(uint8_t)g_ulink.ring[j]);
                }
            }
            {
                /* full wire frame (SOF/header/CRC) for decoder round-trip */
                static uint8_t fr[600];
                uint16_t flen = frame_encode_ex(0x01u, 0u, 0x00u,
                                                (const uint8_t *)g_ulink.ring, n,
                                                fr, (uint16_t)sizeof(fr));
                uint16_t j2;
                printf(" frame=");
                for (j2 = 0; j2 < flen; j2++) {
                    printf("%02X", fr[j2]);
                }
            }
            printf("\n");
            fflush(stdout);
            continue;
        }
        if (strncmp(line, "SMGRTX", 6) == 0) {
            /* CR-T01-54-A telemetry egress leg: replicate the product
             * call-site contract — smgr_snapshot() into a CONTIGUOUS
             * array, then build/send through the product app_tx. The
             * STATUS leg (CMDDISPATCH get_sensor_status) exercises the
             * real product call site in command_handler.c. With the
             * stub's target-like NON-contiguous storage, any caller
             * that walks smgr_sample(0) as an array base makes slot 1
             * read out-of-entry bytes -> sensor_corrupt -> the runner
             * case cmd_egress_identity_crt0154a fails. */
            sensor_sample_t snap[2];
            uint8_t n = smgr_snapshot(snap, 2u);
            (void)app_tx_telemetry(7u, 4321u, snap, n);
            printf("SMGRTX n=%u\n", (unsigned)n);
            fflush(stdout);
            continue;
        }
        if (strncmp(line, "EGTEL", 5) == 0) {
            /* CR-T01-54-A-2: drive the PRODUCT telemetry call site —
             * app_main.c's static on_cycle_done, exactly as the target
             * invokes it when a sampling cycle completes. With the
             * target-like non-contiguous stub storage, reverting that
             * call site to "smgr_sample(0) as array base" makes slot 1
             * read out-of-entry bytes -> sensor_corrupt -> the runner
             * case cmd_appmain_egress_guard_crt0154a fails. */
            on_cycle_done(9u, 777u);
            printf("EGTEL ok\n");
            fflush(stdout);
            continue;
        }
        if (strncmp(line, "EGSTA", 5) == 0) {
            /* CR-T01-54-A-2: drive the PRODUCT status-transition call
             * site — app_main.c's static on_status_changed. booted is a
             * test seam (same TU): APP_Init cannot run on the host (it
             * dereferences the flash vector table at 0x08000000), and
             * the flag only gates the send decision. First call sees
             * slot 1 transition 0 -> error, so the frame is emitted. */
            booted = 1;
            on_status_changed(888u);
            printf("EGSTA ok\n");
            fflush(stdout);
            continue;
        }
        if (strncmp(line, "INTEG", 5) == 0) {
            /* canonical-attribution judge (CR-T01-51): polluted entry ->
             * rewritten to the slot's flash-constant identity + 2001 */
            static sensor_sample_t dirty;
            static char g_id[7] = {(char)1,(char)7,(char)0xDA,(char)'E',
                                   (char)1,(char)0xD1,0};
            static char g_ty[3] = {0x60,0x62,0};
            extern void entry_log_capture(const char *l);
            static const entry_canon_t canon =
                { "sensor_002", "BH1750" };
            uint8_t rewritten;
            uint16_t n;
            dirty.id = g_id;
            dirty.type = g_ty;
            dirty.status = (sensor_status_t)3;
            dirty.error_code = 0x08003664;
            dirty.error_message = "";
            dirty.has_temp = 0; dirty.has_hum = 0; dirty.has_lux = 0;
            dirty.temp_c_t = 0; dirty.hum_rh_t = 0; dirty.lux_t = 0;
            rewritten = entry_integrity_check(&dirty, &canon, 1u,
                                              entry_log_capture);
            n = msg_build_telemetry((char *)g_ulink.ring, 512, 1u, 1000u,
                                    &dirty, 1);
            printf("INTEG rewritten=%u log=", (unsigned)rewritten);
            printf("%s", entry_log_last()[0] ? entry_log_last() : "-");
            printf(" payload=");
            {
                uint16_t j;
                for (j = 0; j < n && j < 512u; j++) {
                    printf("%02X", (unsigned)(uint8_t)g_ulink.ring[j]);
                }
            }
            printf("\n");
            fflush(stdout);
            continue;
        }
        if (strncmp(line, "STUBMODE ", 9) == 0) {
            extern void stub_set_polluted(uint8_t on);
            fprintf(stderr, "STUBMODE-HIT\n");
            fflush(stdout);
            stub_set_polluted((uint8_t)atoi(line + 9));
            continue;
        }
        if (strncmp(line, "STACKGUARD", 10) == 0) {
            static uint8_t sb[2048];
            uint32_t used;
            stack_guard_fill(sb, sizeof(sb));
            sb[2048 - 100] = 0x11;              /* simulate 100 B usage */
            used = stack_guard_scan(sb, sizeof(sb));
            printf("SG used=%u (expect 100)\n", (unsigned)used);
            stack_guard_fill(sb, sizeof(sb));
            used = stack_guard_scan(sb, sizeof(sb));   /* untouched -> 0 */
            printf("SG untouched_used=%u (expect 0)\n", (unsigned)used);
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
            int pump;
            char frbuf[512];
            /* main-loop TX pump: the product queue only hands a slot to the
             * stub capture when kicked (no DMA ISR on host) */
            for (pump = 0; pump < 8; pump++) {
                utx_kick();
                utx_on_tx_complete();
            }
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
                   (unsigned long)h_diag.crc_errors,
                   (unsigned long)h_diag.length_errors,
                   (unsigned long)h_diag.unknown_type,
                   (unsigned long)h_diag.dropped_frames,
                   (unsigned long)h_diag.buffer_overflow);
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
