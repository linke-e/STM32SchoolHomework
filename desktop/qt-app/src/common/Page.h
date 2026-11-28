// Page.h — 分页返回封装（头文件状态：[PENDING] → Agent 00 批准）。
//
// 约束来源：
//   - DATABASE_SCHEMA §7：历史查询必须限定 device_id 与时间范围，并强制
//     LIMIT/分页上限（默认 1000 行/页）；禁止无界查询进入 UI 线程。
//   - INTERFACE_CONTRACTS「Qt Infrastructure → Business API」：查询强制分页上限；
//     曲线查询以 telemetry_messages 的时间范围驱动、按 message_id 连接。
//
// 分页语义（游标式，避免 OFFSET 在持续写入数据上的漂移）：
//   查询按 received_at_utc_ms / occurred_at_utc_ms / created_at_utc_ms DESC 排序，
//   首页传 cursorUtcMs 缺省（取最新）；下一页传上一页返回的 nextCursorUtcMs
//   （= 本页最后一行的时间戳，查询条件为 < cursor，严格排他）。
//   hasMore = 本页取满 limit；nextCursorUtcMs 仅在 items 非空时有值。
#ifndef SIO_COMMON_PAGE_H
#define SIO_COMMON_PAGE_H

#include <QList>
#include <QtGlobal>

#include <optional>

namespace sio {

// 强制分页上限（属 PENDING 头文件的一部分，随包提交 Agent 00 确认）：
//   默认每页 1000 行（DATABASE_SCHEMA §3「已知范围限制」）；调用方可显式请求
//   更多，但仓储层将其钳制到 kMaxPageLimit，防止无界查询。
inline constexpr int kDefaultPageLimit = 1000;
inline constexpr int kMaxPageLimit = 10000;

template <typename T>
struct Page {
    QList<T> items;
    int limit = kDefaultPageLimit;          // 实际生效的页大小（已钳制）
    bool hasMore = false;                   // 取满 limit 即为 true（可能还有下一页）
    std::optional<qint64> nextCursorUtcMs;  // 下一页时间游标（本页最后一条的时间戳）
    // 复合游标次键（文本型：message_id / command_id 等）：查询按 (时间 DESC,
    // 次键 DESC) 取行，下一页条件为「时间 < nextCursorUtcMs OR (时间 = AND
    // 次键 < nextCursorId)」，保证同毫秒多行的稳定分页。
    std::optional<QString> nextCursorId;
    // 复合游标次键（数值型：device_events.id 等）；语义同上，二选一使用。
    std::optional<qint64> nextCursorNum;
};

} // namespace sio

#endif // SIO_COMMON_PAGE_H
