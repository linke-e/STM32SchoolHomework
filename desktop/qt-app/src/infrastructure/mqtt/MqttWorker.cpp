// MqttWorker.cpp — 接收管线（八步校验 → 归一化 → 持久化 → 信号）与命令发布路径。
//
// 幂等/去重依据（MQTT v1.2 §5/§10）：telemetry/event/response 按 message_id 去重；
// status 不去重（最后到达者为准）。telemetry 另有数据库主键兜底。
#include "infrastructure/mqtt/MqttWorker.h"

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/diagnostics/IngestStats.h"
#include "infrastructure/logging/Logger.h"
#include "infrastructure/mqtt/TopicManager.h"
#include "infrastructure/protocol/Mappers.h"
#include "infrastructure/protocol/MessageValidator.h"
#include "infrastructure/protocol/Registries.h"

#include <QDateTime>
#include <QMetaEnum>
#include <QtMqtt/qmqttsubscription.h>
#include <QUuid>
#include <QVariant>

namespace sio {

namespace {
const char* kSubsystem = "infra.mqtt";
// CR-T03-8：SUBACK 确认超时。本机/局域网 Broker 的 SUBACK 在毫秒级返回，
// 5 s 仍无确认即视为「订阅请求未被确认」，记录逐过滤器状态并断开重连重订阅。
constexpr int kSubscribeConfirmTimeoutMs = 5000;

QString newMessageId()
{
    // 推荐 小写 UUIDv4（message_id ≤64 字符，标准 36 字符形式合规）
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
QString newCommandId()
{
    // command_id 受 DATA_SCHEMA §1 ID 格式约束（≤32 字符）→ 32 位十六进制无连字符
    return QUuid::createUuid().toString(QUuid::Id128);
}

bool isQueryCommandName(const QString& name)
{
    const registry::CommandSpec* c = registry::findCommand(name);
    return c && c->isQuery;
}
} // namespace

MqttWorker::MqttWorker(DatabaseManager& db, QObject* parent)
    : QObject(parent)
    , m_devices(db, QStringLiteral("mqtt"))
    , m_events(db, QStringLiteral("mqtt"))
    , m_telemetry(db, QStringLiteral("mqtt"))
    , m_commands(db, QStringLiteral("mqtt"))
{
    // 注：QMqttClient 不在此处构造（本对象构造于主线程）——见 createClient()
    // 的 CR-T03-4 根因说明。重连定时器仅在实际断开后触发，届时 client 已存在。

    m_reconnectTimer = new QTimer(this);
    m_reconnectTimer->setSingleShot(true);
    connect(m_reconnectTimer, &QTimer::timeout, this, [this]() {
        if (!m_stopping && m_client) {
            INFRA_LOG.info(QStringLiteral("重连尝试（backoff=%1ms）").arg(m_backoffMs));
            m_client->connectToHost();
        }
    });

    m_tickTimer = new QTimer(this);
    m_tickTimer->setInterval(250);
    connect(m_tickTimer, &QTimer::timeout, this, &MqttWorker::tick);

    // CR-T03-8：订阅确认超时定时器（单次；每次连接/重订阅重新计时）
    m_subscribeTimer = new QTimer(this);
    m_subscribeTimer->setSingleShot(true);
    connect(m_subscribeTimer, &QTimer::timeout, this, &MqttWorker::onSubscribeTimeout);
}

void MqttWorker::createClient()
{
    // CR-T03-4 根因修复：QMqttConnection 为 QMqttClientPrivate 值成员
    //（qmqttclient_p.h:40，非 QObject child）——moveToThread 不迁移其亲和。
    // 主线程构造会使内部连接对象亲和留驻主线程：socket 回调经 queued 跨线程
    // 进主线程状态机、notifier 使能来自错误线程（QSocketNotifier 告警）、
    // CONNECT 包永不发出、并伴发 UB 崩溃（最小复现台判决：
    // CR-T03-4_evidence——主线程构造 0 CONNECT+告警；worker 线程构造全链干净）。
    if (m_client)
        return;
    m_client = new QMqttClient(this);
    m_client->setProtocolVersion(QMqttClient::MQTT_3_1_1);
    m_client->setCleanSession(true); // MQTT §1 冻结
    connect(m_client, &QMqttClient::connected, this, &MqttWorker::onConnected);
    connect(m_client, &QMqttClient::disconnected, this, &MqttWorker::onDisconnected);
    connect(m_client, &QMqttClient::errorChanged, this, &MqttWorker::onError);
    connect(m_client, &QMqttClient::messageReceived, this, &MqttWorker::onMessage);
}

MqttWorker::~MqttWorker()
{
    stop();
}

void MqttWorker::startConnect(const MqttConfig& config)
{
    auto v = config.validate();
    if (!v.isOk()) {
        emit errorOccurred(v.error());
        return;
    }
    m_config = config;
    m_stopping = false;
    m_backoffMs = m_config.reconnectInitialMs;
    createClient(); // 本线程（worker）内构造——CR-T03-4
    m_client->setHostname(m_config.host);
    m_client->setPort(m_config.port);
    m_client->setUsername(m_config.username);
    m_client->setPassword(m_config.password);
    m_client->setKeepAlive(m_config.keepAliveSec);
    m_client->setClientId(m_config.generateClientId()); // 每次启动重新生成
    INFRA_LOG.info(QStringLiteral("连接 Broker：%1").arg(m_config.maskedDescription()));
    m_client->connectToHost();
    m_tickTimer->start();
}

void MqttWorker::stop()
{
    if (!m_stopping) {
        m_stopping = true;
        m_reconnectTimer->stop();
        m_tickTimer->stop();
        // m_client 可能为 null（startConnect 从未执行的关停路径）
        if (m_client && m_client->state() != QMqttClient::Disconnected)
            m_client->disconnectFromHost();
    }
}

void MqttWorker::subscribeAll()
{
    // CleanSession=true：每次连接后必须重新订阅（MQTT §1）
    m_subscribeTimer->stop();
    m_confirmedSubscriptions.clear();
    m_subscribeConfirmed = false;
    ++m_subscribeAttempt;
    // 正常路径：旧订阅已在 onConnected() 开头同步回收，这里必然为空。
    Q_ASSERT(m_subscriptions.isEmpty());

    const QList<QString> filters = TopicManager::subscriptionFilters();
    for (const QString& filter : filters) {
        QMqttSubscription* sub = m_client->subscribe(filter, 1); // QoS 1
        if (!sub) {
            INFRA_LOG.error(QStringLiteral("订阅请求失败（subscribe() 返回空）：%1").arg(filter));
            continue;
        }
        // CR-T03-8：只有收到 SUBACK（state → Subscribed）才记确认；Error 立即告警。
        connect(sub, &QMqttSubscription::stateChanged, this,
                [this, sub](QMqttSubscription::SubscriptionState st) {
                    if (st == QMqttSubscription::Subscribed) {
                        m_confirmedSubscriptions.insert(sub->topic().filter());
                        checkSubscribeConfirmed();
                    } else if (st == QMqttSubscription::Error) {
                        INFRA_LOG.error(
                            QStringLiteral("订阅被 Broker 拒绝：%1（reason_code=%2）")
                                .arg(sub->topic().filter())
                                .arg(int(sub->reasonCode())));
                    }
                });
        m_subscriptions.append(sub);
    }
    INFRA_LOG.info(QStringLiteral("已发出订阅请求（%1 过滤器，QoS1），等待 SUBACK 确认（订阅尝试 #%2）")
                       .arg(filters.size())
                       .arg(m_subscribeAttempt));
    m_subscribeTimer->start(kSubscribeConfirmTimeoutMs);
}

QString MqttWorker::subscriptionStateName(int state)
{
    static const QMetaEnum meta =
        QMetaEnum::fromType<QMqttSubscription::SubscriptionState>();
    const char* key = meta.valueToKey(state);
    return key ? QString::fromLatin1(key) : QStringLiteral("Unknown");
}

void MqttWorker::checkSubscribeConfirmed()
{
    if (!m_connected || m_subscribeConfirmed)
        return;
    const int need = TopicManager::subscriptionFilters().size();
    if (m_confirmedSubscriptions.size() < need)
        return;
    m_subscribeTimer->stop();
    m_subscribeConfirmed = true;
    m_subscribeAttempt = 0;
    // CR-T03-8：这行日志只能在 4/4 SUBACK 确认之后出现（此前它紧跟订阅请求）。
    INFRA_LOG.info(QStringLiteral("订阅已完成（%1/%1 SUBACK 确认，QoS1）").arg(need));
}

void MqttWorker::onSubscribeTimeout()
{
    if (!m_connected || m_subscribeConfirmed)
        return;
    // CR-T03-8：逐过滤器记录订阅对象状态（取证：收到 SUBACK 的、仍 Pending 的、Error 的）
    QStringList states;
    for (QMqttSubscription* sub : m_subscriptions) {
        if (!sub)
            continue;
        states << QStringLiteral("%1=%2")
                      .arg(sub->topic().filter(),
                           subscriptionStateName(int(sub->state())));
    }
    const int need = TopicManager::subscriptionFilters().size();
    INFRA_LOG.warn(
        QStringLiteral("订阅未确认（%1/%2，%3 ms 内无 SUBACK）：%4 —— 断开重连并重新订阅（订阅尝试 #%5）")
            .arg(m_confirmedSubscriptions.size())
            .arg(need)
            .arg(kSubscribeConfirmTimeoutMs)
            .arg(states.join(QStringLiteral("，")),
                 QString::number(m_subscribeAttempt)));
    // 干净会话整体重建：不在「待确认」状态下删除订阅对象（QMqttConnection 的
    // m_pendingSubscriptionAck 仍持有指针），一律走断线→重连→重新订阅。
    m_subscribeTimer->stop();
    if (m_client && m_client->state() != QMqttClient::Disconnected)
        m_client->disconnectFromHost();
}

void MqttWorker::onConnected()
{
    m_connected = true;
    m_connectedSinceMs = QDateTime::currentMSecsSinceEpoch();
    m_backoffMs = m_config.reconnectInitialMs; // 成功连接后复位退避
    // CR-T03-8 根因修复（顺序很关键）：QMqttSubscription 析构时若状态仍是
    // Subscribed 会调用 unsubscribe()，而 unsubscribe 按 **topic** 查找「当前
    // 活动订阅」。历史缺陷正是在重连后先建新订阅、再（deleteLater）销毁旧订阅，
    // 于是旧对象的析构把刚建立的新订阅取消掉（UNSUBSCRIBE 发向 Broker，本地
    // 仍显示已订阅 → 静默收不到任何消息）。
    // 现在改为：在本槽（CONNACK 已执行 cleanSubscriptions，订阅表与待确认表
    // 均为空）里**先同步回收旧对象，再创建新订阅**。此刻析构触发的 unsubscribe
    // 找不到同名活动订阅，不会发出报文、也不会注册待确认项。
    for (QMqttSubscription* old : m_subscriptions)
        delete old;
    m_subscriptions.clear();
    emit connectionStateChanged(true);
    INFRA_LOG.info(QStringLiteral("Broker 已连接（CleanSession=true），开始订阅…"));
    subscribeAll();
}

void MqttWorker::onDisconnected()
{
    m_connected = false;
    // CR-T03-8：连接一断，上一轮的 SUBACK 确认全部作废（CleanSession=true）
    m_subscribeTimer->stop();
    m_confirmedSubscriptions.clear();
    m_subscribeConfirmed = false;
    // 注意：这里**不销毁**订阅对象——Qt 的 m_pendingSubscriptionAck 可能仍
    // 持有未确认（SUBSCRIBE 已发但 SUBACK 未到）的对象指针，断开时销毁会留下
    // 悬垂指针，下次 CONNACK 的 cleanSubscriptions() 会解引用崩溃。
    // 旧对象统一在下一轮 onConnected()（CONNACK 已清理订阅表之后）同步回收。
    emit connectionStateChanged(false);
    INFRA_LOG.warn(QStringLiteral("Broker 连接断开"));
    if (!m_stopping)
        scheduleReconnect();
}

void MqttWorker::scheduleReconnect()
{
    // 指数退避：初始 1 秒，倍增，上限 60 秒（MQTT §10；参数来自配置）
    m_reconnectTimer->start(m_backoffMs);
    m_backoffMs = qMin(m_backoffMs * qMax(2, m_config.reconnectMultiplier),
                       m_config.reconnectMaxMs);
}

void MqttWorker::onError(QMqttClient::ClientError error)
{
    if (error == QMqttClient::ClientError::NoError)
        return;
    // 统一映射为注册码 4002（mqtt_disconnected 类；语义细节进 detail）
    static const QMetaEnum meta = QMetaEnum::fromType<QMqttClient::ClientError>();
    emitError(4002, QStringLiteral("MQTT 客户端错误：%1").arg(meta.valueToKey(int(error))),
              true);
}

void MqttWorker::onMessage(const QByteArray& message, const QMqttTopicName& topic)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString t = topic.name();
    // CR-T03-7：先计「收到」，再走校验——这样「没收到 / 收到被丢 / 写库失败」
    // 三类状态在计数上可区分（此前无任何观测点）。
    IngestStats::instance().onReceived(now, t.endsWith(QStringLiteral("/telemetry")));
    ValidateResult v = m_validator.validate(t, message);
    if (!v.ok) {
        IngestStats::instance().onDroppedValidation();
        logReject(t, v.failure);
        // Qt 自检 schema_mismatch → 写事件（DB §4.3）；device 取 Topic 段；
        // Topic 亦不合法 → 仅记日志。
        if (v.failure.schemaMismatch) {
            ParsedTopic p;
            if (TopicManager::parse(t, &p)) {
                PlannedEvent ev;
                ev.deviceId = p.deviceId;
                ev.eventType = QStringLiteral("schema_mismatch");
                ev.severity = QStringLiteral("error");
                ev.message = QStringLiteral("接收校验第 %1 步失败：%2")
                                 .arg(v.failure.step)
                                 .arg(v.failure.detail);
                ev.occurredAtUtcMs = now;
                ev.rawJson = QString::fromUtf8(message);
                auto ins = m_devices.registerIfMissing(p.deviceId);
                if (!ins.isOk())
                    INFRA_LOG.error(QStringLiteral("registerIfMissing 失败: %1")
                                        .arg(ins.error().toString()));
                auto r = m_events.insert(ev);
                if (!r.isOk()) {
                    IngestStats::instance().onIngestFailed(now);
                    INFRA_LOG.error(QStringLiteral("schema_mismatch 事件落库失败: %1")
                                        .arg(r.error().toString()));
                } else {
                    IngestStats::instance().onIngestOk(now, 1);
                }
            }
        }
        return;
    }

    switch (v.message.type) {
    case MsgType::Telemetry:
        handleTelemetry(v.message, message, now);
        break;
    case MsgType::Status:
        handleStatus(v.message, message, now);
        break;
    case MsgType::Event:
        handleEvent(v.message, message, now);
        break;
    case MsgType::Response:
        handleResponse(v.message, message, now);
        break;
    case MsgType::Command:
        // Qt 不应收到 command（发布方向）；防御性记录。
        INFRA_LOG.warn(QStringLiteral("收到 command 类型消息（Qt 非接收方），忽略：%1").arg(t));
        break;
    }
}

void MqttWorker::logReject(const QString& topic, const ValidationFailure& f) const
{
    INFRA_LOG.warn(QStringLiteral("丢弃消息 topic=%1 step=%2 code=%3: %4")
                       .arg(topic)
                       .arg(f.step)
                       .arg(f.code, f.detail));
}

void MqttWorker::emitError(int code, const QString& message, bool retryable,
                           const QString& detail)
{
    emit errorOccurred(AppError::make(code, message, QLatin1String(kSubsystem),
                                      retryable, detail));
}

// ---------------------------------------------------------------- telemetry

void MqttWorker::handleTelemetry(const ValidatedMessage& msg, const QByteArray& raw,
                                 qint64 now)
{
    // 幂等（message_id；telemetry 范围，MQTT §10）
    if (!m_dedup.firstTime(msg.topicDeviceId, msg.messageId)) {
        IngestStats::instance().onDroppedDuplicate();
        INFRA_LOG.debug(QStringLiteral("telemetry 重复投递已跳过：%1").arg(msg.messageId));
        return;
    }

    TelemetryMapping mapping = mapTelemetry(msg, now);

    // 序列间隙只做丢失检测统计（UART §2.1 / DB §4.2）
    const auto seqOut = m_seqTracker.sample(msg.topicDeviceId, mapping.data.sequence);
    if (seqOut.gap > 0)
        INFRA_LOG.debug(QStringLiteral("sequence 跳号 %1（device=%2）丢失检测统计")
                            .arg(seqOut.gap)
                            .arg(msg.topicDeviceId));

    // sensor_error 事件候选 → 60 s 限频（同一 device+sensor 至多 1 条，DB §4.3）
    QList<PlannedEvent> kept;
    for (const PlannedEvent& ev : mapping.sensorErrorCandidates) {
        if (ev.rateKey.isEmpty() || m_sensorErrorLimiter.allow(ev.rateKey, now))
            kept.append(ev);
    }

    auto out = m_telemetry.insertTelemetry(mapping.data,
                                           QString::fromUtf8(raw), kept);
    if (!out.isOk()) {
        // db_write_failed：错误通道上报；库不可写时事件无法落库（DB §4.3），仅日志
        IngestStats::instance().onIngestFailed(now);
        INFRA_LOG.error(QStringLiteral("遥测落库失败: %1").arg(out.error().toString()));
        emitError(out.error().code(), QStringLiteral("遥测落库失败"), true,
                  out.error().detail());
    } else if (out.value().duplicate) {
        IngestStats::instance().onDroppedDuplicate();
        INFRA_LOG.debug(QStringLiteral("telemetry 幂等跳过（DB 主键冲突）：%1")
                            .arg(mapping.data.messageId));
    } else {
        quint64 rows = 0;
        for (const SensorData& s : mapping.data.sensors)
            rows += quint64(s.metrics.size());
        IngestStats::instance().onIngestOk(now, rows);
    }
    // 无论落库成败，实时信号照发（实时视图不因存储故障中断；错误另经 errorOccurred）
    emit telemetryReceived(mapping.data);
}

// ---------------------------------------------------------------- status

void MqttWorker::handleStatus(const ValidatedMessage& msg, const QByteArray& raw,
                              qint64 now)
{
    Q_UNUSED(raw);
    // status 不做 message_id 去重（MQTT §5 冻结；遗嘱 message_id 会话内固定）
    DeviceStatus st = mapStatus(msg, now);

    DeviceStatusApply apply;
    apply.deviceId = st.deviceId;
    apply.state = st.state;
    apply.firmwareVersion = st.firmwareVersion;
    apply.receivedAtUtcMs = now;
    auto out = m_devices.applyStatus(apply);
    if (!out.isOk()) {
        IngestStats::instance().onIngestFailed(now);
        INFRA_LOG.error(QStringLiteral("status 应用失败: %1").arg(out.error().toString()));
        emitError(out.error().code(), QStringLiteral("status 落库失败"), true,
                  out.error().detail());
    } else {
        IngestStats::instance().onIngestOk(now, 1);
    }
    emit deviceStatusChanged(st);
}

// ---------------------------------------------------------------- event

void MqttWorker::handleEvent(const ValidatedMessage& msg, const QByteArray& raw,
                             qint64 now)
{
    // 幂等（message_id；event 范围）
    if (!m_dedup.firstTime(msg.topicDeviceId, msg.messageId)) {
        IngestStats::instance().onDroppedDuplicate();
        return;
    }

    DeviceEvent ev = mapEvent(msg, now);
    // 事件也是"通过校验的网关消息"→ last_seen 更新（DB §4.1）
    auto touch = m_devices.touchFromGateway(msg.topicDeviceId, now);
    if (!touch.isOk())
        INFRA_LOG.error(QStringLiteral("event touch 失败: %1").arg(touch.error().toString()));

    auto ins = m_events.insertMqttEvent(ev.deviceId, ev.eventType, ev.severity,
                                        ev.message,
                                        ev.occurredAtUtc.isValid()
                                            ? ev.occurredAtUtc.toMSecsSinceEpoch()
                                            : now,
                                        QString::fromUtf8(raw));
    if (!ins.isOk()) {
        IngestStats::instance().onIngestFailed(now);
        emitError(ins.error().code(), QStringLiteral("event 落库失败"), true,
                  ins.error().detail());
    } else {
        IngestStats::instance().onIngestOk(now, 1);
    }
    emit eventReceived(ev);
}

// ---------------------------------------------------------------- response

void MqttWorker::handleResponse(const ValidatedMessage& msg, const QByteArray& raw,
                                qint64 now)
{
    // 幂等（message_id；response 范围）
    if (!m_dedup.firstTime(msg.topicDeviceId, msg.messageId)) {
        IngestStats::instance().onDroppedDuplicate();
        return;
    }

    CommandResponse resp = mapResponse(msg, now);
    const QString rawText = QString::fromUtf8(raw);

    // last_seen 更新（response 亦可触发，DB §4.1）
    auto touch = m_devices.touchFromGateway(msg.topicDeviceId, now);
    if (!touch.isOk())
        INFRA_LOG.error(QStringLiteral("response touch 失败: %1").arg(touch.error().toString()));

    // 查询类 success 的 data 结构校验（MQTT §7.3；命令名取自关联的 command_history）
    auto rowRes = m_commands.find(resp.commandId);
    if (rowRes.isOk() && rowRes.value().has_value() && resp.result == QStringLiteral("success")
        && !resp.data.isEmpty()) {
        const CommandHistoryRow& row = *rowRes.value();
        if (isQueryCommandName(row.command)) {
            // 从 raw 重放解析 data 做结构校验
            json::ParseResult pr = json::parse(raw); // raw 已是 QByteArray
            if (pr.ok) {
                QString err;
                if (!validateResponseDataForCommand(row.command,
                                                    pr.value.key(QStringLiteral("data")),
                                                    &err)) {
                    INFRA_LOG.warn(QStringLiteral("查询响应 data 结构校验失败（%1）: %2")
                                       .arg(row.command, err));
                }
            }
        }
    }

    if (m_book.contains(resp.commandId)) {
        // pending → 终态迁移（DB §4.4）
        auto done = m_commands.completePending(resp.commandId, resp.result, rawText, now);
        if (!done.isOk()) {
            IngestStats::instance().onIngestFailed(now);
            INFRA_LOG.error(QStringLiteral("命令完成落库失败: %1").arg(done.error().toString()));
            emitError(done.error().code(), QStringLiteral("命令终态落库失败"), true,
                      done.error().detail());
            return;
        }
        if (!done.value()) {
            // 并发竞争：pending 已由超时迁移 → 按迟到处理
            auto late = m_commands.appendLateResponse(resp.commandId, rawText);
            if (late.isOk())
                IngestStats::instance().onIngestOk(now, 1);
            else
                IngestStats::instance().onIngestFailed(now);
        } else {
            m_book.remove(resp.commandId);
            IngestStats::instance().onIngestOk(now, 1);
        }
        emit commandResponseReceived(resp);
        return;
    }

    auto rowRes2 = m_commands.find(resp.commandId);
    if (rowRes2.isOk() && rowRes2.value().has_value()) {
        const CommandHistoryRow& row = *rowRes2.value();
        if (row.status == QStringLiteral("pending")) {
            // 进程重启后 Book 为空、库中仍 pending → 仍可迁移（响应先于超时到达）
            auto done = m_commands.completePending(resp.commandId, resp.result,
                                                   rawText, now);
            if (done.isOk() && done.value()) {
                IngestStats::instance().onIngestOk(now, 1);
                emit commandResponseReceived(resp);
            } else if (!done.isOk()) {
                IngestStats::instance().onIngestFailed(now);
            }
            return;
        }
        // 迟到响应：追加记录，不改已呈现终态（DB §4.4）
        auto late = m_commands.appendLateResponse(resp.commandId, rawText);
        if (late.isOk())
            IngestStats::instance().onIngestOk(now, 1);
        else {
            IngestStats::instance().onIngestFailed(now);
            INFRA_LOG.warn(QStringLiteral("迟到响应记录失败: %1").arg(late.error().toString()));
        }
        emit commandResponseReceived(resp); // UI 可提示"迟到响应"
        INFRA_LOG.info(QStringLiteral("迟到响应已记录（command_id=%1，终态=%2）")
                           .arg(resp.commandId, row.status));
        return;
    }

    // 无法关联任何 pending/历史命令：仅记录，不驱动状态迁移（J6/Q6）
    INFRA_LOG.warn(QStringLiteral("无法关联的 response（command_id=%1）——仅记录")
                       .arg(resp.commandId));
}

// ---------------------------------------------------------------- command publish

void MqttWorker::handlePublishCommand(const CommandRequest& requestIn)
{
    CommandRequest request = requestIn;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (request.commandId.isEmpty())
        request.commandId = newCommandId(); // command_id 由 Qt 生成（可由调用方预生成）

    // pending 软上限（超出拒绝发布——同设备并发闸门；UI 侧 SHOULD 已禁用入口）。
    // F4 裁量（XR-T04-T03-001）：detail 附 device_id/command_id 供 UI 关联命令卡片。
    if (m_book.pendingCount(request.deviceId) >= m_config.maxPendingPerDevice) {
        emitError(5004,
                  QStringLiteral("设备 %1 pending 命令已达上限 %2，拒绝发布")
                      .arg(request.deviceId)
                      .arg(m_config.maxPendingPerDevice),
                  false,
                  QStringLiteral("device_id=%1 command_id=%2 pending=%3")
                      .arg(request.deviceId, request.commandId)
                      .arg(m_book.pendingCount(request.deviceId)));
        return;
    }

    // 防御：connectToBroker 从未执行（未创建 client）时拒绝发布（兜底；
    // 业务层发送闸门已先行阻断）
    if (!m_client) {
        emitError(5004, QStringLiteral("Broker 未连接（连接尚未初始化），拒绝发布"),
                  false,
                  QStringLiteral("device_id=%1 command_id=%2")
                      .arg(request.deviceId, request.commandId));
        return;
    }

    const QString messageId = newMessageId();
    auto env = buildCommandEnvelope(request, now, messageId);
    if (!env.isOk()) {
        // F4 裁量：校验拒绝（1001/1002/1003）detail 附 command_id/device_id
        emitError(env.error().code(), env.error().message(), false,
                  QStringLiteral("command_id=%1 device_id=%2 command=%3 | %4")
                      .arg(request.commandId, request.deviceId, request.command)
                      .arg(env.error().detail()));
        return;
    }

    // 先落 pending（不可发出未跟踪的命令），再发布（DB §4.4）
    auto ins = m_commands.insertPending(request, env.value().requestJson, now);
    if (!ins.isOk()) {
        INFRA_LOG.error(QStringLiteral("pending 落库失败: %1").arg(ins.error().toString()));
        emitError(ins.error().code(), QStringLiteral("命令 pending 落库失败"), true,
                  ins.error().detail());
        return;
    }

    const qint32 rc = m_client->publish(env.value().topic, env.value().json,
                                        /*qos=*/1, /*retain=*/false);
    if (rc == 0) {
        // 发布立即失败：本地置 timeout 并按超时语义通知（与本地超时同一呈现路径）
        auto to = m_commands.markTimeout(request.commandId, now);
        if (!to.isOk())
            INFRA_LOG.error(QStringLiteral("publish 失败后置 timeout 失败: %1")
                                .arg(to.error().toString()));
        CommandResponse resp;
        resp.commandId = request.commandId;
        resp.result = QStringLiteral("timeout");
        resp.errorCode = 1006;
        resp.message = QStringLiteral("本地发布失败（MQTT 未入队）");
        emit commandResponseReceived(resp);
        emitError(5004, QStringLiteral("命令发布失败（publish 返回 0）"), true,
                  QStringLiteral("command_id=%1 device_id=%2 topic=%3")
                      .arg(request.commandId, request.deviceId,
                           env.value().topic));
        return;
    }

    m_book.start(request, messageId, now);
    INFRA_LOG.info(QStringLiteral("命令已发布 device=%1 command=%2 command_id=%3 "
                                  "（超时 %4 ms）")
                       .arg(request.deviceId, request.command, request.commandId)
                       .arg(m_config.commandTimeoutMs));
}

void MqttWorker::tick()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    logIngestHealth(now);
    for (auto& hit : m_book.expire(now, m_config.commandTimeoutMs)) {
        // Qt 本地超时判定（INTERFACE_CONTRACTS：自发布起算，> 5000ms 默认）
        auto to = m_commands.markTimeout(hit.commandId, now);
        if (!to.isOk())
            INFRA_LOG.error(QStringLiteral("timeout 落库失败: %1").arg(to.error().toString()));
        emit commandResponseReceived(hit.response); // UI 呈现 timeout 态
        INFRA_LOG.info(QStringLiteral("命令本地超时 command_id=%1 device=%2")
                           .arg(hit.commandId, hit.deviceId));
    }
}

void MqttWorker::logIngestHealth(qint64 now)
{
    // CR-T03-7 §1：让"在线但不入库"可见。
    //   - 每 60 s 一条信息级接收统计（发版前取证；正常运行时用于比对收到/入库）；
    //   - 停滞告警（每 120 s 至多一条）：
    //       a) 收到过消息，但 ≥2 分钟没有一次成功入库（写库失败/被丢弃的迹象）；
    //       b) 已连接 ≥3 分钟且一条消息都没收到（订阅/路由/网关侧可疑）。
    IngestStats& stats = IngestStats::instance();
    const IngestStatsSnapshot s = stats.snapshot();
    if (now - m_lastStatsLogMs >= 60000) {
        m_lastStatsLogMs = now;
        if (m_connected)
            INFRA_LOG.info(QStringLiteral("接收统计：%1").arg(stats.summary()));
    }
    if (!m_connected || now - m_lastStallWarnMs < 120000)
        return;
    constexpr qint64 kStallMs = 120000;
    constexpr qint64 kNoReceiveMs = 180000;
    if (stats.ingestStalled(now, kStallMs)) {
        m_lastStallWarnMs = now;
        const qint64 idleSec =
            (s.lastIngestOkUtcMs > 0 ? now - s.lastIngestOkUtcMs
                                     : now - s.firstReceiveUtcMs) / 1000;
        INFRA_LOG.warn(
            QStringLiteral("入库停滞：已 %1 秒无成功入库（%2）——请保存现场并检查数据库路径/写权限")
                .arg(idleSec)
                .arg(stats.summary()));
    } else if (s.received == 0 && m_connectedSinceMs > 0
               && now - m_connectedSinceMs > kNoReceiveMs) {
        m_lastStallWarnMs = now;
        INFRA_LOG.warn(QStringLiteral("已连接 %1 秒但未收到任何消息（订阅/路由/网关侧可疑）")
                           .arg((now - m_connectedSinceMs) / 1000));
    }
}

} // namespace sio
