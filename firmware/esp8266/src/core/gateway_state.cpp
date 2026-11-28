// ============================================================================
// gateway_state.cpp
// ============================================================================
#include "gateway_state.h"
#include <stdio.h>
#include <string.h>

namespace gw {

void GatewayStats::reset() {
    memset(this, 0, sizeof(*this));
}

void GatewayStats::diag_line(char* out, uint16_t cap, uint32_t now_ms) const {
    snprintf(out, cap,
             "[diag t=%lu] cmd(rx=%lu rj1001=%lu rj1002=%lu rj1003=%lu rj1004=%lu "
             "busydrop=%lu valdrop=%lu unmatched=%lu dedup=%lu dedupbad=%lu to=%lu) "
             "net(mqtt=%lu wifi=%lu schema=%lu uartunexpected=%lu) "
             "q(ok=%lu proactive=%lu tel=%lu)",
             (unsigned long)now_ms,
             (unsigned long)commands_received,
             (unsigned long)commands_rejected_1001,
             (unsigned long)commands_rejected_1002,
             (unsigned long)commands_rejected_1003,
             (unsigned long)commands_rejected_1004,
             (unsigned long)commands_discarded_busy,
             (unsigned long)commands_discarded_validation,
             (unsigned long)commands_unmatched_response,
             (unsigned long)dedup_replays,
             (unsigned long)dedup_unusable,
             (unsigned long)timeout_responses,
             (unsigned long)mqtt_reconnects,
             (unsigned long)wifi_reconnects,
             (unsigned long)schema_mismatches,
             (unsigned long)uart_unexpected_type,
             (unsigned long)query_completed,
             (unsigned long)query_completed_by_proactive,
             (unsigned long)telemetry_published);
}

} // namespace gw
