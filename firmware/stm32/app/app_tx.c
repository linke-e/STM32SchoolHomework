/**
 * app_tx.c — frame send helper (single-threaded main loop only).
 */
#include "app_tx.h"
#include "protocol/frame_encoder.h"
#include "bsp/uart_txq.h"

static char    payload_buf[512];   /* §5: bounded serialization buffer */
static uint8_t frame_buf[540];     /* >= FRAME_MAX_LEN */
static uint16_t tx_seq_u16 = 0;    /* transport counter (§2.1), wraps */

static uint8_t send_payload(uint8_t msg_type, uint16_t plen)
{
    uint16_t flen;

    if (plen == 0u || plen > FRAME_MAX_PAYLOAD) {
        return 0;   /* overflow -> never send a truncated payload (§5) */
    }
    flen = frame_encode_ex(msg_type, tx_seq_u16++, 0x00u,
                           (const uint8_t *)payload_buf, plen,
                           frame_buf, (uint16_t)sizeof(frame_buf));
    if (flen == 0u) {
        return 0;
    }
    return utx_push(frame_buf, flen);
}

uint8_t app_tx_telemetry(uint32_t seq, uint32_t uptime,
                         const sensor_sample_t *s, uint8_t n)
{
    return send_payload(MSG_TYPE_TELEMETRY,
                        msg_build_telemetry(payload_buf,
                                            (uint16_t)sizeof(payload_buf),
                                            seq, uptime, s, n));
}

uint8_t app_tx_heartbeat(uint32_t uptime, const diag_counters_t *cnt)
{
    return send_payload(MSG_TYPE_HEARTBEAT,
                        msg_build_heartbeat(payload_buf,
                                            (uint16_t)sizeof(payload_buf),
                                            uptime, cnt));
}

uint8_t app_tx_device_info(void)
{
    return send_payload(MSG_TYPE_DEVICE_INFO,
                        msg_build_device_info(payload_buf,
                                              (uint16_t)sizeof(payload_buf)));
}

uint8_t app_tx_sensor_status(uint32_t uptime, const sensor_sample_t *s,
                             uint8_t n)
{
    return send_payload(MSG_TYPE_SENSOR_STATUS,
                        msg_build_sensor_status(payload_buf,
                                                (uint16_t)sizeof(payload_buf),
                                                uptime, s, n));
}

uint8_t app_tx_response(const char *cmd_id, resp_result_t res, int32_t code,
                        const char *msg, uint8_t with_applied,
                        uint32_t applied_ms)
{
    return send_payload(MSG_TYPE_RESPONSE,
                        msg_build_response(payload_buf,
                                           (uint16_t)sizeof(payload_buf),
                                           cmd_id, res, code, msg,
                                           with_applied, applied_ms));
}
