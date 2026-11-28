#pragma once
// ============================================================================
// msg_ids.h — message_id 生成（UUIDv4 形式，DATA_SCHEMA §1）。
// 格式：8-4-4-4-12 小写十六进制，含 version=4/variant 位；匹配
// ^[A-Za-z0-9_-]{1,64}$。随机源：ESP8266 硬件 RNG（os_random / ESP.random）。
// ============================================================================
#include <stdint.h>

namespace gw {
namespace msgid {

// 生成 UUIDv4 形式 message_id 到 out（≥37 字节，NUL 结尾）
void generate(char* out);

} // namespace msgid
} // namespace gw
