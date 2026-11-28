// ============================================================================
// crc16.cpp — CRC-16/MODBUS 双实现（判据 tools/simulators/protocol/crc.py 的
// C++ 对应物；语义必须逐字节一致，冲突时以 UART_PROTOCOL v1.2 §2.2 为准）。
// ============================================================================
#include "crc16.h"

namespace gw {

static const uint16_t REFLECTED_POLY = 0xA001; // 0x8005 的位反转

uint16_t crc16_modbus_bitwise(const uint8_t* data, size_t len) {
    uint16_t crc = CRC16_INIT;
    for (size_t i = 0; i < len; ++i) {
        crc ^= (uint16_t)(data[i] & 0xFF);
        for (int b = 0; b < 8; ++b) {
            if (crc & 0x0001)
                crc = (uint16_t)((crc >> 1) ^ REFLECTED_POLY);
            else
                crc = (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

namespace {
struct CrcTable {
    uint16_t t[256];
    CrcTable() {
        for (int i = 0; i < 256; ++i) {
            uint16_t c = (uint16_t)i;
            for (int b = 0; b < 8; ++b)
                c = (uint16_t)((c & 1) ? ((c >> 1) ^ REFLECTED_POLY) : (c >> 1));
            t[i] = c;
        }
    }
};
const CrcTable& crc_table() {
    static const CrcTable TAB; // 首次使用构造（constexpr 兼容性考虑用运行期构造）
    return TAB;
}
} // namespace

uint16_t crc16_modbus_table(const uint8_t* data, size_t len) {
    const CrcTable& tab = crc_table();
    uint16_t crc = CRC16_INIT;
    for (size_t i = 0; i < len; ++i)
        crc = (uint16_t)(((crc >> 8) & 0x00FF) ^ tab.t[(crc ^ (data[i] & 0xFF)) & 0x00FF]);
    return crc;
}

bool crc16_self_test() {
    static const uint8_t CHECK_INPUT[9] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    if (crc16_modbus_bitwise(CHECK_INPUT, 9) != CRC16_CHECK_VALUE) return false;
    if (crc16_modbus_table(CHECK_INPUT, 9) != CRC16_CHECK_VALUE) return false;
    if (crc16_modbus_bitwise(NULL, 0) != CRC16_INIT) return false; // 空输入保持初值（TV-CRC-002）
    if (crc16_modbus_table(NULL, 0) != CRC16_INIT) return false;
    return true;
}

} // namespace gw
