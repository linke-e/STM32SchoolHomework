#pragma once
// ============================================================================
// crc16.h — CRC-16/MODBUS（冻结参数，UART_PROTOCOL §2.2）。
//
//   poly=0x8005（反射形式 0xA001），init=0xFFFF，refin/refout=true，xorout=0x0000
//   计算范围：version 首字节至 payload 末字节（不含 SOF、不含 CRC 字段）
//   发送顺序：低字节（LSB）在前
//   验签值："123456789" → 0x4B37（TV-CRC-001，启动时必须自测）
//
// 双实现（逐位 + 查表）供互验（TV-CRC-007）；产品发送/校验路径使用查表法。
// ============================================================================
#include <stdint.h>
#include <stddef.h>

namespace gw {

static const uint16_t CRC16_INIT = 0xFFFF;
static const uint16_t CRC16_CHECK_VALUE = 0x4B37; // "123456789"

// 逐位反射算法（独立实现 1）
uint16_t crc16_modbus_bitwise(const uint8_t* data, size_t len);

// 256 项查表法（独立实现 2，产品路径）
uint16_t crc16_modbus_table(const uint8_t* data, size_t len);

// 项目默认入口
inline uint16_t crc16_modbus(const uint8_t* data, size_t len) {
    return crc16_modbus_table(data, len);
}

// 线上字节：低字节在前（UART §2.2）
inline void crc16_to_wire(uint16_t crc, uint8_t out[2]) {
    out[0] = (uint8_t)(crc & 0xFF);
    out[1] = (uint8_t)((crc >> 8) & 0xFF);
}

// TV-CRC-001 启动自测：验签 + 空输入 + 双实现等价
bool crc16_self_test();

} // namespace gw
