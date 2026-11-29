// tst_business_commands.cpp — CommandService 状态机/闸门/迟到响应（Qt Test）。
//
// 覆盖（任务书「实现的接口」）：命令 UI 状态机 pending/success/rejected/timeout
//（error 保留 error_code 细节）、迟到响应提示（不改终态）、发送闸门
//（Broker 未连接/设备 offline/未知/同设备 pending）、DATA_SCHEMA §1 ID 校验、
// MQTT §8 区间校验。发布器以桩注入（不经网络/Broker）。
#include "business/CommandService.h"
#include "business/MetricCatalog.h"
#include "business/Validation.h"
#include "infrastructure/database/CommandRepository.h"

#include <QSignalSpy>
#include <QTest>

namespace sio {

namespace {

// 发布桩：记录调用，可选择性丢弃。
class StubPublisher : public ICommandPublisher {
public:
    void publish(const QString& deviceId, const CommandRequest& request) override
    {
        lastDeviceId = deviceId;
        lastRequest = request;
        ++publishCalls;
    }
    QString lastDeviceId;
    CommandRequest lastRequest;
    int publishCalls = 0;
};

CommandResponse makeResponse(const QString& commandId, const QString& result,
                             int code, const QString& message)
{
    CommandResponse resp;
    resp.commandId = commandId;
    resp.result = result;
    resp.errorCode = code;
    resp.message = message;
    return resp;
}

} // namespace

class TstBusinessCommands : public QObject {
    Q_OBJECT

private slots:
    // ---- Validation（DATA_SCHEMA §1 / MQTT §8） ----
    void idFormatValidation()
    {
        QVERIFY(Validation::isValidId(QStringLiteral("stm32_001")));
        QVERIFY(Validation::isValidId(QStringLiteral("a")));
        QVERIFY(Validation::isValidId(QStringLiteral("_x")));
        QVERIFY(Validation::isValidId(QStringLiteral("ab-cd_12")));
        QVERIFY(Validation::isValidId(QStringLiteral("01234567890123456789012345678901"))); // 32（上边界）
        QVERIFY(!Validation::isValidId(QString()));
        QVERIFY(!Validation::isValidId(QStringLiteral("012345678901234567890123456789012"))); // 33
        QVERIFY(!Validation::isValidId(QStringLiteral("STM32")));   // 大写
        QVERIFY(!Validation::isValidId(QStringLiteral("ab cd")));   // 空格
        QVERIFY(!Validation::isValidId(QStringLiteral("-abc")));    // 首字符连字符
        // 精确整串匹配：尾随换行必须拒绝（DATA_SCHEMA §1）
        QVERIFY(!Validation::isValidId(QStringLiteral("abc\n")));
        QVERIFY(!Validation::isValidId(QStringLiteral(" abc")));
    }

    void intervalRangeValidation()
    {
        QVERIFY(Validation::isValidSamplingInterval(kSamplingIntervalMinMs));
        QVERIFY(Validation::isValidSamplingInterval(kSamplingIntervalMaxMs));
        QVERIFY(Validation::isValidSamplingInterval(5000));
        QVERIFY(!Validation::isValidSamplingInterval(kSamplingIntervalMinMs - 1));
        QVERIFY(!Validation::isValidSamplingInterval(kSamplingIntervalMaxMs + 1));
    }

    // ---- 发送闸门（O5 重点项之三） ----
    void sendGates()
    {
        StubPublisher stub;
        CommandService service(&stub);

        // Broker 未连接（默认 brokerConnectedOf 为空 → false）
        auto check = service.checkSendable(QStringLiteral("stm32_001"), 5000);
        QVERIFY(check == CommandService::SendCheck::BrokerDisconnected);

        service.brokerConnectedOf = []() { return true; };
        // 设备状态未知
        check = service.checkSendable(QStringLiteral("stm32_001"), 5000);
        QVERIFY(check == CommandService::SendCheck::DeviceStateUnknown);

        service.deviceStateOf = [](const QString& deviceId) {
            return deviceId == QStringLiteral("stm32_001")
                       ? QStringLiteral("online")
                       : (deviceId == QStringLiteral("stm32_002")
                              ? QStringLiteral("offline")
                              : QStringLiteral("unknown"));
        };
        check = service.checkSendable(QStringLiteral("stm32_002"), 5000);
        QVERIFY(check == CommandService::SendCheck::DeviceOffline);
        check = service.checkSendable(QStringLiteral("stm32_003"), 5000);
        QVERIFY(check == CommandService::SendCheck::DeviceStateUnknown);

        check = service.checkSendable(QStringLiteral("bad id!"), 5000);
        QVERIFY(check == CommandService::SendCheck::DeviceIdInvalid);
        check = service.checkSendable(QStringLiteral("stm32_001"), 1999);
        QVERIFY(check == CommandService::SendCheck::IntervalOutOfRange);
        check = service.checkSendable(QStringLiteral("stm32_001"), 5000);
        QVERIFY(check == CommandService::SendCheck::Ok);
    }

    void sendGeneratesValidCommandId()
    {
        StubPublisher stub;
        CommandService service(&stub);
        service.brokerConnectedOf = []() { return true; };
        service.deviceStateOf = [](const QString&) { return QStringLiteral("online"); };

        const auto outcome =
            service.sendSamplingInterval(QStringLiteral("stm32_001"), 5000);
        QVERIFY(outcome.ok);
        QCOMPARE(stub.publishCalls, 1);
        QCOMPARE(stub.lastDeviceId, QStringLiteral("stm32_001"));
        QCOMPARE(stub.lastRequest.command, QStringLiteral("set_sampling_interval"));
        QCOMPARE(stub.lastRequest.parameters.size(), 1);
        QCOMPARE(stub.lastRequest.parameters.value(QStringLiteral("interval_ms")).toInt(),
                 5000);
        // command_id：DATA_SCHEMA §1（小写 32 位十六进制）
        const QString id = stub.lastRequest.commandId;
        QCOMPARE(id.size(), 32);
        QVERIFY(Validation::isValidId(id));
        QVERIFY(service.hasPending(QStringLiteral("stm32_001")));
        // 同设备 pending → 闸门拦截
        QVERIFY(service.checkSendable(QStringLiteral("stm32_001"), 5000)
                == CommandService::SendCheck::PendingExists);
        // 其他设备不受影响（pending 闸门按设备；设备 B 在线可发）
        QVERIFY(service.checkSendable(QStringLiteral("stm32_002"), 5000)
                == CommandService::SendCheck::Ok);
    }

    void publishGatePreventsInvalidSend()
    {
        StubPublisher stub;
        CommandService service(&stub);
        service.brokerConnectedOf = []() { return true; };
        service.deviceStateOf = [](const QString&) { return QStringLiteral("online"); };
        const auto outcome =
            service.sendSamplingInterval(QStringLiteral("stm32_001"), 100); // 越界
        QVERIFY(!outcome.ok);
        QCOMPARE(stub.publishCalls, 0); // 未发布（先校验后提交）
        QVERIFY(!service.hasPending(QStringLiteral("stm32_001")));
    }

    // ---- 状态机迁移（每态独立命令；迟到响应不改终态） ----
    void stateTransitions()
    {
        StubPublisher stub;
        CommandService service(&stub);
        service.brokerConnectedOf = []() { return true; };
        service.deviceStateOf = [](const QString&) { return QStringLiteral("online"); };

        QSignalSpy updatedSpy(&service, &CommandService::commandUpdated);
        QSignalSpy lateSpy(&service, &CommandService::lateResponse);

        // pending → success
        const auto c1 = service.sendSamplingInterval(QStringLiteral("stm32_001"), 5000);
        QVERIFY(c1.ok);
        QCOMPARE(updatedSpy.size(), 1); // 发布登记
        service.onResponse(makeResponse(c1.record.commandId,
                                        QStringLiteral("success"), 0,
                                        QStringLiteral("ok")));
        QCOMPARE(updatedSpy.size(), 2);
        {
            const auto* rec = service.record(c1.record.commandId);
            QVERIFY(rec);
            QCOMPARE(rec->status, QStringLiteral("success"));
            QCOMPARE(rec->errorCode, 0);
        }
        QVERIFY(!service.hasPending(QStringLiteral("stm32_001")));

        // pending → rejected（状态保留原始 result，error_code 细节保留）
        const auto c2 = service.sendSamplingInterval(QStringLiteral("stm32_001"), 10000);
        QVERIFY(c2.ok);
        service.onResponse(makeResponse(c2.record.commandId,
                                        QStringLiteral("rejected"), 1003,
                                        QStringLiteral("out of range")));
        {
            const auto* rec = service.record(c2.record.commandId);
            QVERIFY(rec);
            QCOMPARE(rec->status, QStringLiteral("rejected"));
            QCOMPARE(rec->errorCode, 1003);
            // 迟到响应：终态保持 + 提示
            service.onResponse(makeResponse(c2.record.commandId,
                                            QStringLiteral("success"), 0,
                                            QStringLiteral("late ok")));
            QCOMPARE(lateSpy.size(), 1);
            QCOMPARE(rec->status, QStringLiteral("rejected")); // 终态不变
            QVERIFY(!rec->lateNote.isEmpty());
        }

        // pending → error（error 归并"失败"展示由呈现层处理，状态机保留 error）
        const auto c3 = service.sendSamplingInterval(QStringLiteral("stm32_001"), 20000);
        QVERIFY(c3.ok);
        service.onResponse(makeResponse(c3.record.commandId,
                                        QStringLiteral("error"), 1005,
                                        QStringLiteral("exec failed")));
        QCOMPARE(service.record(c3.record.commandId)->status, QStringLiteral("error"));
        QCOMPARE(service.record(c3.record.commandId)->errorCode, 1005);

        // pending → timeout（infrastructure 合成本地超时 timeout/1006）
        const auto c4 = service.sendSamplingInterval(QStringLiteral("stm32_001"), 30000);
        QVERIFY(c4.ok);
        service.onResponse(makeResponse(c4.record.commandId,
                                        QStringLiteral("timeout"), 1006,
                                        QStringLiteral("Qt 本地超时判定")));
        {
            const auto* rec = service.record(c4.record.commandId);
            QCOMPARE(rec->status, QStringLiteral("timeout"));
            QCOMPARE(rec->errorCode, 1006);
            QCOMPARE(lateSpy.size(), 1); // error 态的迟到不算（未发）
        }
        QVERIFY(!service.hasPending(QStringLiteral("stm32_001")));
    }

    void unknownResponseIgnored()
    {
        StubPublisher stub;
        CommandService service(&stub);
        // 无法关联的 response：不崩溃、不产生记录（infrastructure 仅记录）
        service.onResponse(makeResponse(QStringLiteral("nonexistent"),
                                        QStringLiteral("success"), 0, QStringLiteral("ok")));
        QVERIFY(service.records().isEmpty());
    }

    // ---- 历史登记（迟到检测覆盖重启前命令） ----
    void applyHistoryAndLateHint()
    {
        StubPublisher stub;
        CommandService service(&stub);
        service.brokerConnectedOf = []() { return true; };
        service.deviceStateOf = [](const QString&) { return QStringLiteral("online"); };

        QList<CommandHistoryRow> rows;
        CommandHistoryRow row;
        row.commandId = QStringLiteral("hist0001");
        row.deviceId = QStringLiteral("stm32_001");
        row.command = QStringLiteral("set_sampling_interval");
        row.status = QStringLiteral("success");
        row.createdAtUtcMs = 1000;
        row.completedAtUtcMs = 1200;
        row.responseJson =
            QStringLiteral("{\"result\":\"success\",\"error_code\":0,"
                           "\"message\":\"ok\",\"applied\":{\"interval_ms\":5000}}");
        rows.append(row);
        service.applyHistory(rows);

        const auto* rec = service.record(QStringLiteral("hist0001"));
        QVERIFY(rec);
        QVERIFY(rec->fromHistory);
        QCOMPARE(rec->errorCode, 0);
        QCOMPARE(rec->applied.value(QStringLiteral("interval_ms")).toInt(), 5000);

        QSignalSpy lateSpy(&service, &CommandService::lateResponse);
        service.onResponse(makeResponse(QStringLiteral("hist0001"),
                                        QStringLiteral("success"), 0, QStringLiteral("ok")));
        QCOMPARE(lateSpy.size(), 1);
        QCOMPARE(lateSpy.at(0).at(1).toString(), QStringLiteral("success")); // heldStatus

        // pending 行忽略（启动恢复已置 timeout 的防御）
        CommandHistoryRow pendingRow;
        pendingRow.commandId = QStringLiteral("hist0002");
        pendingRow.deviceId = QStringLiteral("stm32_001");
        pendingRow.status = QStringLiteral("pending");
        rows.clear();
        rows.append(pendingRow);
        service.applyHistory(rows);
        QVERIFY(service.record(QStringLiteral("hist0002")) == nullptr);
    }
};

} // namespace sio

QTEST_MAIN(sio::TstBusinessCommands)
#include "tst_business_commands.moc"
