/**
 * app_config.h — Agent 01 firmware compile-time configuration.
 *
 * Single point of tunable constants. Values marked [FROZEN] come from the
 * protocol baseline and must not change without an ADR:
 *   - UART_PROTOCOL.md v1.2 §2/§4.2/§5/§6/§7
 *   - DATA_SCHEMA.md v1.2 §1/§2/§5
 *   - MQTT_PROTOCOL.md v1.2 §8 (command whitelist)
 *
 * Owner: Agent 01 (firmware/stm32 directory)
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* ------------------------------------------------------------------ */
/* Identity (DATA_SCHEMA §1 ID format: ^[a-z0-9_][a-z0-9_-]{0,31}$)    */
/* ------------------------------------------------------------------ */
#define APP_DEVICE_ID           "stm32_001"
#define APP_DEVICE_MODEL        "STM32F103C8T6"
#define APP_FIRMWARE_VERSION    "1.0.0"
/* V1.0 fixed wire-protocol identity (UART_PROTOCOL §4.2): */
#define APP_PROTOCOL_VERSION    "1.0"

/* ------------------------------------------------------------------ */
/* Sampling / heartbeat (UART_PROTOCOL v1.2 §7, ADR-0003 J17)          */
/* ------------------------------------------------------------------ */
#define APP_SAMPLING_MIN_MS     2000u      /* [FROZEN] capabilities.min  */
#define APP_SAMPLING_MAX_MS     3600000u   /* [FROZEN] capabilities.max  */
#define APP_SAMPLING_DEFAULT_MS 5000u      /* [FROZEN] capabilities.def  */
#define APP_HEARTBEAT_PERIOD_MS 10000u     /* [FROZEN] default; configurable 1000..60000 */
/* Defensive guard: a command frame must be answered within this budget
 * (UART_PROTOCOL v1.2 §7). The implementation path is synchronous and
 * sub-millisecond; this is a hard backstop that maps overrun to 1005.  */
#define APP_CMD_EXEC_BUDGET_MS  1000u

/* ------------------------------------------------------------------ */
/* UART transport (UART_PROTOCOL v1.2 §1/§2/§6)                        */
/* ------------------------------------------------------------------ */
#define APP_UART_BAUDRATE       115200u    /* [FROZEN] 115200 8N1 */
#define APP_RX_RING_SIZE        1024u      /* [FROZEN] >= 1024 B  (power of two) */
#define APP_RX_PAYLOAD_MAX      512u       /* [FROZEN] payload_length cap */
#define APP_FRAME_MAX           523u       /* [FROZEN] 2+1+1+1+2+2+512+2 */
/* single-frame staging must be <= 525 B (UART_PROTOCOL §6)            */
#define APP_INTERBYTE_TIMEOUT_MS 100u      /* [FROZEN] strictly greater triggers */

/* TX queue: bounded, drops newest on full (internal stat, not a protocol
 * counter). Slot must hold one full frame. */
#define APP_TX_QUEUE_SLOTS      4u
#define APP_TX_SLOT_CAP         532u       /* >= APP_FRAME_MAX + slack */

/* ------------------------------------------------------------------ */
/* Sensor fleet (exactly these two in V1.0; array caps are [FROZEN])   */
/* ------------------------------------------------------------------ */
#define APP_SENSOR_COUNT        2u         /* protocol cap is 8 (§4.1) */
#define APP_SENSOR_ID_DHT22     "sensor_001"
#define APP_SENSOR_TYPE_DHT22   "DHT22"    /* [FROZEN] registry string */
#define APP_SENSOR_ID_BH1750    "sensor_002"
#define APP_SENSOR_TYPE_BH1750  "BH1750"   /* [FROZEN] registry string */

/* DHT22 minimum read interval (UART_PROTOCOL §7 / HARDWARE §5)        */
#define APP_DHT22_MIN_INTERVAL_MS 2000u
/* A sampling cycle must settle within this deadline or missing sensors
 * are reported with an error code (never fake values).                */
#define APP_CYCLE_DEADLINE_MS   500u

/* BH1750: 7-bit address. ADDR pin low on the common FVI module = 0x23. */
#define APP_BH1750_ADDR_LOW     0x23u
#define APP_BH1750_ADDR_HIGH    0x5Cu
#define APP_BH1750_ADDR         APP_BH1750_ADDR_LOW

/* Metric registry ranges, in 0.1 units (DATA_SCHEMA v1.2 §2) [FROZEN] */
#define APP_RANGE_TEMP_MIN_T    (-400)     /* -40.0 C */
#define APP_RANGE_TEMP_MAX_T    800        /*  80.0 C */
#define APP_RANGE_HUM_MIN_T     0          /*   0.0 %RH */
#define APP_RANGE_HUM_MAX_T     1000       /* 100.0 %RH */
#define APP_RANGE_LUX_MIN_T     0          /*   0.0 lx */
#define APP_RANGE_LUX_MAX_T     546125     /* 54612.5 lx */

/* ------------------------------------------------------------------ */
/* Debug console (USART2 PA2, poll TX only). 0 = compiled out.         */
/* Bring-up aid; protocol behaviour never depends on it.               */
/* ------------------------------------------------------------------ */
#ifndef APP_DEBUG_UART
#define APP_DEBUG_UART          1
#endif

#endif /* APP_CONFIG_H */
