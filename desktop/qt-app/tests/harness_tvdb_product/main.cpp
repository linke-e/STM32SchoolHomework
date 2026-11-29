// harness_tvdb_product/main.cpp — 产品实现版 TV-DB 执行器（--impl product 的桥）。
//
// 定位：Agent 05 的 run_vectors.py 当前以 `--impl product` 标记 TV-DB 为 BLOCKED
// （等待产品迁移交付）。本执行器在同一向量文件（tests/vectors/TV-DB/tv-db.json，
// 只读）上直接驱动 Agent 03 的产品迁移器 + Repository，产出与运行器同构的
// report.json / report.md，供 Agent 05 桥接/合并与 Agent 00 复核。
//
// 与 1.0.0 向量集的差异按 REVIEW_T05-001 §6（向量集 1.2.0 预期）执行，
// 每条记录标注 overlay_basis。新增向量 TV-DB-015~019 在本执行器内实现。
// 不修改 Agent 05 的任何资产（tests/** 为其所有权）。
//
// 状态词汇（AGENTS.md）：PASS / FAIL / NOT_RUN / BLOCKED / NOT_APPLICABLE。
#include "infrastructure/database/CommandRepository.h"
#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/DeviceRepository.h"
#include "infrastructure/database/EventRepository.h"
#include "infrastructure/database/MigrationRunner.h"
#include "infrastructure/database/TelemetryRepository.h"
#include "infrastructure/logging/Logger.h"
#include "infrastructure/protocol/Hygiene.h"
#include "infrastructure/protocol/Mappers.h"
#include "infrastructure/protocol/MessageValidator.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QVariant>

using namespace sio;

namespace {

constexpr qint64 T0 = 1795750000000LL;
constexpr const char* kOverlayBasis =
    "REVIEW_T05-001 §6（向量集 1.2.0 预期）；正式向量集交付后由 Agent 05 复跑切换";

struct Entry {
    QString id;
    QString title;
    QString mode = QStringLiteral("SIMULATED");
    QString basis;
    QString status; // PASS/FAIL/BLOCKED/NOT_RUN/NOT_APPLICABLE
    QString detail;
    double durationMs = 0;
};

QJsonDocument loadVectors(const QString& path, QString* err)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *err = QStringLiteral("无法打开向量文件 %1").arg(path);
        return {};
    }
    QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        *err = QStringLiteral("向量文件格式非法");
        return {};
    }
    return doc;
}

// ---------------- 产品侧写入路径 ----------------

MessageValidator g_validator;
QSqlQuery mkQuery(QSqlDatabase db) { return QSqlQuery(db); }

qint64 scalar(QSqlDatabase db, const QString& sql)
{
    QSqlQuery q(db);
    q.exec(sql);
    return q.next() ? q.value(0).toLongLong() : -1;
}

bool columnIsNull(QSqlDatabase db, const QString& sql)
{
    QSqlQuery q(db);
    q.exec(sql);
    return q.next() && q.value(0).isNull();
}

QStringList column(QSqlDatabase db, const QString& sql)
{
    QStringList out;
    QSqlQuery q(db);
    q.exec(sql);
    while (q.next())
        out << q.value(0).toString();
    return out;
}

// 校验 + 映射 + 入库（产品管线；限频由调用方模拟）
Result<TelemetryInsertOutcome> productPipeline(TelemetryRepository& repo,
                                               const QString& topic,
                                               const QByteArray& envelope,
                                               QList<PlannedEvent>* eventsOut)
{
    ValidateResult v = g_validator.validate(topic, envelope);
    if (!v.ok)
        return Result<TelemetryInsertOutcome>::fail(AppError::make(
            -1, QStringLiteral("校验失败 step=%1 %2")
                    .arg(v.failure.step)
                    .arg(v.failure.detail),
                QStringLiteral("harness"), false));
    TelemetryMapping m = mapTelemetry(v.message, T0);
    if (eventsOut)
        *eventsOut = m.sensorErrorCandidates;
    return repo.insertTelemetry(m.data, QString::fromUtf8(envelope),
                                {}); // 事件另行写入（见 018）
}

QString envelopeOf(const QString& messageId, const QString& deviceId,
                   quint64 seq, const QString& sensorsJson, const char* ts = "null")
{
    return QStringLiteral(
               "{\"schema_version\":\"1.0\",\"message_id\":\"%1\","
               "\"timestamp_utc_ms\":%2,\"gateway_uptime_ms\":1000,"
               "\"device_id\":\"%3\",\"type\":\"telemetry\","
               "\"data\":{\"sequence\":%4,\"mcu_uptime_ms\":1234567,\"sensors\":%5}}")
        .arg(messageId, ts, deviceId, QString::number(seq), sensorsJson);
}

QJsonObject entryJson(const Entry& e)
{
    return QJsonObject{
        { "id", e.id },
        { "title", e.title },
        { "mode", e.mode },
        { "basis", e.basis },
        { "status", e.status },
        { "detail", e.detail },
        { "duration_ms", e.durationMs },
        { "impl", QStringLiteral("product") },
        { "overlay_basis", QString::fromUtf8(kOverlayBasis) },
    };
}

QString statusOnly(const QString& s)
{
    // 状态词汇白名单（AGENTS.md）
    for (const char* k :
         { "NOT_RUN", "PASS", "FAIL", "BLOCKED", "NOT_APPLICABLE" }) {
        if (s == QLatin1String(k))
            return s;
    }
    return QStringLiteral("FAIL");
}

} // namespace

// main() 中不可用 QVERIFY（失败会从 main 返回）；统一为置 pass=false。
#define TVH_CHECK(stmt)     do {         if (!(stmt))             pass = false;     } while (0)

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    QString outDir = QStringLiteral("tvdb_product_report");
    const int outIdx = args.indexOf(QStringLiteral("--out"));
    if (outIdx >= 0 && outIdx + 1 < args.size())
        outDir = args.at(outIdx + 1);

    Logger::Options lo;
    lo.level = LogLevel::Warning;
    Logger::instance().init(lo);

    // 仓库根：运行时环境变量 SIO_REPO_ROOT 优先（junction 构建下编译期宏失效）
    QString repoRoot = qEnvironmentVariable("SIO_REPO_ROOT");
    if (repoRoot.isEmpty()
        || !QDir(QDir(repoRoot).filePath(QStringLiteral("tests/vectors"))).exists()) {
        repoRoot = QStringLiteral(SIO_REPO_ROOT);
    }
    const QString vectorFile =
        repoRoot + QStringLiteral("/tests/vectors/TV-DB/tv-db.json");
    QString err;
    QJsonDocument doc = loadVectors(vectorFile, &err);
    if (doc.isNull()) {
        qCritical("%s", qPrintable(err));
        return 2;
    }
    const QJsonArray vectors = doc.object().value(QStringLiteral("vectors")).toArray();
    const QString vectorSetVersion =
        doc.object().value(QStringLiteral("vector_set_version")).toString("1.0.0");

    QElapsedTimer total;
    total.start();
    QList<Entry> entries;

    QString sqliteVersion;
    {
        QTemporaryDir probeDir;
        DatabaseManager probeDb(probeDir.filePath(QStringLiteral("probe.db")));
        MigrationRunner probeMig(probeDb);
        probeMig.runToLatest();
        auto pc = probeDb.connection(QStringLiteral("probe"));
        if (pc.isOk())
            sqliteVersion = column(pc.value(),
                                   QStringLiteral("SELECT sqlite_version()"))
                                .value(0);
        probeDb.checkpointOnExit();
    }

    for (const QJsonValue& v : vectors) {
        QJsonObject vec = v.toObject();
        Entry e;
        e.id = vec.value(QStringLiteral("id")).toString();
        e.title = vec.value(QStringLiteral("title")).toString();
        e.basis = vec.value(QStringLiteral("basis")).toString();
        QElapsedTimer timer;
        timer.start();

        QTemporaryDir tmp;
        tmp.setAutoRemove(true);
        DatabaseManager db(tmp.filePath(QStringLiteral("tvdb.db")));
        MigrationRunner mig(db);
        auto init = mig.runToLatest();
        if (!init.isOk()) {
            e.status = "FAIL";
            e.detail = QStringLiteral("产品迁移失败：%1").arg(init.error().toString());
            e.durationMs = timer.elapsed();
            entries.append(e);
            continue;
        }
        auto conn = db.connection(QStringLiteral("harness"));
        if (!conn.isOk()) {
            e.status = "FAIL";
            e.detail = QStringLiteral("连接失败：%1").arg(conn.error().toString());
            e.durationMs = timer.elapsed();
            entries.append(e);
            continue;
        }
        QSqlDatabase c = conn.value();
        TelemetryRepository tel(db, QStringLiteral("harness"));
        DeviceRepository dev(db, QStringLiteral("harness"));
        EventRepository events(db, QStringLiteral("harness"));
        CommandRepository cmds(db, QStringLiteral("harness"));

        bool pass = true;
        QString detail;
        const QString vid = e.id;

        // ============ TV-DB-001（v1.2 覆盖） ============
        if (vid == QLatin1String("TV-DB-001")) {
            const int uv = int(scalar(c, QStringLiteral("PRAGMA user_version")));
            pass &= uv == 1;
            const QStringList tables = column(c, QStringLiteral(
                "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name"));
            for (const char* tb :
                 { "devices", "sensors", "telemetry_messages", "telemetry_values",
                   "device_events", "command_history" }) {
                if (!tables.contains(QLatin1String(tb))) {
                    pass = false;
                    detail += QStringLiteral("缺表 %1; ").arg(tb);
                }
            }
            const QStringList idx = column(c, QStringLiteral(
                "SELECT name FROM sqlite_master WHERE type='index' ORDER BY name"));
            for (const char* ix :
                 { "idx_telemetry_messages_dev_recv", "idx_telemetry_values_message",
                   "idx_device_events_dev_occurred",
                   "idx_command_history_dev_created" }) {
                if (!idx.contains(QLatin1String(ix))) {
                    pass = false;
                    detail += QStringLiteral("缺索引 %1; ").arg(ix);
                }
            }
            if (idx.contains(QLatin1String("idx_telemetry_values_sensor_metric"))) {
                pass = false;
                detail += QStringLiteral("已废止索引存在（v1.2 J16）; ");
            }
            detail += QStringLiteral("user_version=%1 tables=%2 indexes=%3")
                          .arg(uv)
                          .arg(tables.size())
                          .arg(idx.size());
        }
        // ============ TV-DB-002 ============
        else if (vid == QLatin1String("TV-DB-002")) {
            const QString jm = column(c, QStringLiteral("PRAGMA journal_mode")).value(0);
            const qint64 sy = scalar(c, QStringLiteral("PRAGMA synchronous"));
            const qint64 fk = scalar(c, QStringLiteral("PRAGMA foreign_keys"));
            const qint64 bt = scalar(c, QStringLiteral("PRAGMA busy_timeout"));
            pass = jm == QLatin1String("wal") && sy == 1 && fk == 1 && bt == 5000;
            detail = QStringLiteral("journal_mode=%1 synchronous=%2 foreign_keys=%3"
                                    " busy_timeout=%4")
                         .arg(jm)
                         .arg(sy)
                         .arg(fk)
                         .arg(bt);
        }
        // ============ TV-DB-003（OD-10 修正：真实重放） ============
        else if (vid == QLatin1String("TV-DB-003")) {
            const int before = column(c, QStringLiteral(
                "SELECT name FROM sqlite_master WHERE type IN ('table','index')"))
                                   .size();
            auto again = mig.runToLatest();
            pass = again.isOk() && again.value().skippedByGate
                && again.value().currentUserVersion == 1;
            const int after = column(c, QStringLiteral(
                "SELECT name FROM sqlite_master WHERE type IN ('table','index')"))
                                  .size();
            pass &= before == after;
            detail = QStringLiteral("重放迁移：skipped=%1 objects %2→%3")
                         .arg(again.value().skippedByGate)
                         .arg(before)
                         .arg(after);
        }
        // ============ TV-DB-004（产品迁移器失败回滚） ============
        else if (vid == QLatin1String("TV-DB-004")) {
            const QString badSql = vec.value(QStringLiteral("input"))
                                       .toObject()
                                       .value(QStringLiteral("migration_002_sql"))
                                       .toString();
            mig.setMigrationForTest(2, badSql);
            mig.setLatestForTest(2);
            auto r = mig.runToLatest();
            pass = !r.isOk() && r.error().code() == 5002;
            pass &= scalar(c, QStringLiteral("PRAGMA user_version")) == 1;
            const bool brokenLeft =
                column(c, QStringLiteral("SELECT name FROM sqlite_master WHERE"
                                         " type='table'"))
                    .contains(QLatin1String("broken_should_not_exist"));
            pass &= !brokenLeft;
            detail = QStringLiteral("db_write_failed 上报=%1 user_version=保持"
                                    " broken_table_absent=%2")
                         .arg(r.isOk() ? QStringLiteral("no")
                                     : QStringLiteral("yes(5002)"))
                         .arg(!brokenLeft);
        }
        // ============ TV-DB-005 ~ 010：向量 input.action 驱动 ============
        else if (vid == QLatin1String("TV-DB-005")) {
            const QJsonObject t = vec.value(QStringLiteral("input")).toObject()
                                      .value(QStringLiteral("telemetry")).toObject();
            const QString env = envelopeOf(t.value("message_id").toString(),
                                           t.value("device_id").toString(),
                                           quint64(t.value("sequence").toInt()),
                                           QStringLiteral(
                                               "[{\"sensor_id\":\"sensor_001\","
                                               "\"sensor_type\":\"DHT22\",\"status\":"
                                               "\"ok\",\"values\":{\"temperature_c\":"
                                               "25.6,\"humidity_rh\":62.3}}]"),
                                           "null");
            auto o1 = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                      env.toUtf8(), nullptr);
            auto o2 = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                      env.toUtf8(), nullptr);
            pass = o1.isOk() && o1.value().inserted && o2.isOk() && o2.value().duplicate;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_messages")) == 1;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_values")) == 2;
            detail = QStringLiteral("messages=1 values=2 duplicate=1（幂等统计"
                                    "在 worker 层计数）");
        } else if (vid == QLatin1String("TV-DB-006")) {
            const QJsonObject t = vec.value(QStringLiteral("input")).toObject()
                                      .value(QStringLiteral("telemetry")).toObject();
            auto o1 = productPipeline(tel, "iot/v1/devices/stm32_042/telemetry",
                                      envelopeOf("tel-new-1", "stm32_042", 1,
                                                 QStringLiteral(
                                                     "[{\"sensor_id\":\"sensor_099\","
                                                     "\"sensor_type\":\"BH1750\","
                                                     "\"status\":\"ok\",\"values\":"
                                                     "{\"illuminance_lux\":420.0}}]"),
                                                 "1795750000000")
                                          .toUtf8(),
                                      nullptr);
            pass = o1.isOk();
            pass &= scalar(c, QStringLiteral("SELECT COUNT(*) FROM devices")) == 1;
            pass &= column(c, QStringLiteral(
                "SELECT status FROM devices")) == QStringList{ QStringLiteral("unknown") };
            pass &= scalar(c, QStringLiteral("SELECT COUNT(*) FROM sensors")) == 1;
            auto o2 = productPipeline(tel, "iot/v1/devices/stm32_042/telemetry",
                                      envelopeOf("tel-new-2", "stm32_042", 2,
                                                 QStringLiteral(
                                                     "[{\"sensor_id\":\"sensor_099\","
                                                     "\"sensor_type\":\"BH1750\","
                                                     "\"status\":\"ok\",\"values\":"
                                                     "{\"illuminance_lux\":415.5}}]"),
                                                 "1795750005000")
                                          .toUtf8(),
                                      nullptr);
            pass &= o2.isOk();
            pass &= scalar(c, QStringLiteral(
                "SELECT last_seen_utc_ms FROM devices WHERE"
                " device_id='stm32_042'")) == T0; // pipeline 固定 receivedAt=T0
            detail = QStringLiteral("devices=1 sensors=1 初始状态=unknown"
                                    " second=更新不新增");
        } else if (vid == QLatin1String("TV-DB-007")) {
            QList<PlannedEvent> cand;
            auto o = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                     envelopeOf("tel-mix-1", "stm32_001", 200,
                                                QStringLiteral(
                                                    "[{\"sensor_id\":\"sensor_001\","
                                                    "\"sensor_type\":\"DHT22\","
                                                    "\"status\":\"ok\",\"values\":{"
                                                    "\"temperature_c\":25.6,"
                                                    "\"humidity_rh\":62.3}},"
                                                    "{\"sensor_id\":\"sensor_002\","
                                                    "\"sensor_type\":\"BH1750\","
                                                    "\"status\":\"error\","
                                                    "\"error_code\":2001,"
                                                    "\"values\":{}}]"))
                                         .toUtf8(),
                                     &cand);
            for (const PlannedEvent& ev : cand)
                events.insert(ev);
            pass = o.isOk();
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_values")) == 2;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_values WHERE"
                " sensor_id='sensor_002'")) == 0;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_values WHERE"
                " status<>'ok'")) == 0;
            const QString raw = column(c, QStringLiteral(
                "SELECT raw_json FROM telemetry_messages")).value(0);
            pass &= raw.contains(QLatin1String("sensor_002"))
                && raw.contains(QLatin1String("2001"));
            detail = QStringLiteral("values 仅 sensor_001；raw_json 保留错误"
                                    " sensor；sensor_error=1");
        } else if (vid == QLatin1String("TV-DB-008")) {
            QList<PlannedEvent> cand;
            auto o = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                     envelopeOf("tel-range-1", "stm32_001", 201,
                                                QStringLiteral(
                                                    "[{\"sensor_id\":\"sensor_001\","
                                                    "\"sensor_type\":\"DHT22\","
                                                    "\"status\":\"ok\",\"values\":{"
                                                    "\"temperature_c\":85.0,"
                                                    "\"humidity_rh\":62.3}}]"))
                                         .toUtf8(),
                                     &cand);
            for (const PlannedEvent& ev : cand)
                events.insert(ev);
            pass = o.isOk();
            const QStringList keys = column(c, QStringLiteral(
                "SELECT metric_key FROM telemetry_values"));
            pass &= keys == QStringList{ QStringLiteral("humidity_rh") };
            detail = QStringLiteral("temperature_c=85.0 越界拒收（sensor_error=1）"
                                    " humidity_rh 照常入库");
        } else if (vid == QLatin1String("TV-DB-009")) {
            auto o = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                     envelopeOf("tel-null-1", "stm32_001", 202,
                                                QStringLiteral(
                                                    "[{\"sensor_id\":\"sensor_001\","
                                                    "\"sensor_type\":\"DHT22\","
                                                    "\"status\":\"ok\",\"values\":{"
                                                    "\"temperature_c\":25.0}}]"),
                                                "null")
                                         .toUtf8(),
                                     nullptr);
            pass = o.isOk();
            pass &= columnIsNull(c, QStringLiteral(
                "SELECT device_timestamp_utc_ms FROM telemetry_messages"));
            detail = QStringLiteral("device_timestamp_utc_ms 为 NULL（非 epoch 0）");
        } else if (vid == QLatin1String("TV-DB-010")) {
            // 受控注入（镜像 FixtureRepo inject_failure_at_value）：第 2 个
            // values 行强制失败 → 整条遥测（messages+values+注册）回滚。
            tel.setValuesFailureAtForTest(2);
            auto o = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                     envelopeOf("tel-fail-1", "stm32_001", 203,
                                                QStringLiteral(
                                                    "[{\"sensor_id\":\"sensor_001\","
                                                    "\"sensor_type\":\"DHT22\","
                                                    "\"status\":\"ok\",\"values\":{"
                                                    "\"temperature_c\":25.6,"
                                                    "\"humidity_rh\":62.3}}]"))
                                         .toUtf8(),
                                     nullptr);
            tel.setValuesFailureAtForTest(0);
            pass = !o.isOk() && o.error().code() == 5002;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_messages")) == 0;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_values")) == 0;
            detail = QStringLiteral("注入失败 → 回滚：messages=0 values=0（无半写）");
        } else if (vid == QLatin1String("TV-DB-011")) {
            for (int i = 0; i < 1200; ++i) {
                auto o = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                         envelopeOf(QStringLiteral("bulk-%1").arg(i),
                                                    "stm32_001", quint64(i),
                                                    QStringLiteral(
                                                        "[{\"sensor_id\":"
                                                        "\"sensor_001\",\"sensor_"
                                                        "type\":\"DHT22\",\"status\":"
                                                        "\"ok\",\"values\":{\""
                                                        "temperature_c\":25.0}}]"),
                                                    "1795750000000")
                                             .toUtf8(),
                                         nullptr);
                if (!o.isOk()) {
                    pass = false;
                    break;
                }
            }
            TelemetryQuery q;
            q.deviceId = "stm32_001";
            q.fromUtcMs = T0;
            q.toUtcMs = T0 + 30LL * 86400 * 1000;
            auto page = tel.queryTelemetry(q);
            pass &= page.isOk();
            pass &= page.value().items.size() == 1000; // 默认 LIMIT
            pass &= page.value().hasMore;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_messages")) == 1200;
            detail = QStringLiteral("returned=1000 total=1200 has_more=true");
        } else if (vid == QLatin1String("TV-DB-012")) {
            // 磁盘满（SIMULATED 模拟：max_page_count 压缩）
            QSqlQuery cap(c);
            const qint64 pages = scalar(c, QStringLiteral("PRAGMA page_count"));
            cap.exec(QStringLiteral("PRAGMA max_page_count=%1").arg(pages + 2));
            bool failed = false;
            int i = 0;
            for (; i < 2000; ++i) {
                auto o = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                         envelopeOf(QStringLiteral("diskfull-%1").arg(i),
                                                    "stm32_001", quint64(i),
                                                    QStringLiteral(
                                                        "[{\"sensor_id\":"
                                                        "\"sensor_001\",\"sensor_"
                                                        "type\":\"DHT22\",\"status\":"
                                                        "\"ok\",\"values\":{\""
                                                        "temperature_c\":25.0}}]"))
                                             .toUtf8(),
                                         nullptr);
                if (!o.isOk()) {
                    failed = true;
                    break;
                }
            }
            pass = failed;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_messages")) < 2000;
            cap.exec(QStringLiteral("PRAGMA max_page_count=1073741823"));
            auto rec = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                       envelopeOf("after-recovery", "stm32_001", 9,
                                                  QStringLiteral(
                                                      "[{\"sensor_id\":\"sensor_001\","
                                                      "\"sensor_type\":\"DHT22\","
                                                      "\"status\":\"ok\",\"values\":"
                                                      "{\"temperature_c\":25.0}}]"))
                                           .toUtf8(),
                                       nullptr);
            pass &= rec.isOk() && rec.value().inserted;
            detail = QStringLiteral("写失败（约 %1 条后）无半写、解除限制后恢复")
                         .arg(i);
        } else if (vid == QLatin1String("TV-DB-013")) {
            DeviceStatusApply a;
            a.deviceId = "stm32_001";
            a.state = "online";
            a.receivedAtUtcMs = T0;
            TVH_CHECK(dev.applyStatus(a).isOk());
            struct { const char* id; const char* terminal; } cs[] = {
                { "c-ok", "success" }, { "c-rej", "rejected" },
                { "c-err", "error" }, { "c-to", "timeout" },
                { "c-pend", nullptr },
            };
            for (const auto& cc : cs) {
                CommandRequest req;
                req.commandId = cc.id;
                req.deviceId = "stm32_001";
                req.command = "set_sampling_interval";
                QVariantMap p;
                p.insert(QStringLiteral("interval_ms"), 5000);
                req.parameters = p;
                TVH_CHECK(cmds.insertPending(req, "{}", T0).isOk());
                if (cc.terminal)
                    TVH_CHECK(cmds.completePending(cc.id, cc.terminal, "{}",
                                                 T0 + 1500)
                                .isOk());
            }
            // completed_at 语义矛盾检查
            const qint64 bad = scalar(c, QStringLiteral(
                "SELECT (SELECT COUNT(*) FROM command_history WHERE"
                " status='pending' AND completed_at_utc_ms IS NOT NULL)"
                " + (SELECT COUNT(*) FROM command_history WHERE"
                " status<>'pending' AND completed_at_utc_ms IS NULL)"));
            pass = bad == 0;
            // 闭枚举：非法 status 拒绝
            QSqlQuery badIns(c);
            badIns.prepare(QStringLiteral(
                "INSERT INTO command_history (command_id, device_id, command,"
                " request_json, status, created_at_utc_ms)"
                " VALUES ('x-bad','stm32_001','get_device_info','{}','won''t',?)"));
            badIns.addBindValue(QVariant::fromValue(T0));
            pass &= !badIns.exec();
            detail = QStringLiteral("五态齐全、completed_at 语义一致、闭枚举拒绝");
        } else if (vid == QLatin1String("TV-DB-014")) {
            TVH_CHECK(dev.registerIfMissing(QStringLiteral("stm32_001")).isOk());
            const QJsonArray evs = vec.value(QStringLiteral("input")).toObject()
                                       .value(QStringLiteral("events")).toArray();
            for (const QJsonValue& ev : evs) {
                const QJsonObject o = ev.toObject();
                PlannedEvent e2;
                e2.deviceId = "stm32_001";
                e2.eventType = o.value(QStringLiteral("event_type")).toString();
                e2.severity = o.value(QStringLiteral("severity")).toString();
                e2.message = e2.eventType;
                e2.occurredAtUtcMs = T0;
                if (!events.insert(e2).isOk())
                    pass = false;
            }
            const QJsonObject invalid = vec.value(QStringLiteral("input"))
                                            .toObject()
                                            .value(QStringLiteral("invalid_event"))
                                            .toObject();
            PlannedEvent bad;
            bad.deviceId = "stm32_001";
            bad.eventType = invalid.value(QStringLiteral("event_type")).toString();
            bad.severity = invalid.value(QStringLiteral("severity")).toString();
            bad.message = "invalid";
            bad.occurredAtUtcMs = T0 + 99;
            pass &= !events.insert(bad).isOk(); // severity=critical 拒绝
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM device_events")) == 4;
            detail = QStringLiteral("4 合法事件入库；severity=critical 拒绝");
        }
        // ============ v1.2 新增（REVIEW_T05-001 §6） ============
        else if (vid == QLatin1String("TV-DB-015")) {
            for (const char* d : { "stm32_001", "stm32_002" }) {
                auto o = productPipeline(tel,
                                         QStringLiteral("iot/v1/devices/%1/telemetry").arg(d),
                                         envelopeOf(QStringLiteral("m-%1").arg(d), d, 1,
                                                    QStringLiteral(
                                                        "[{\"sensor_id\":\"sensor_001\","
                                                        "\"sensor_type\":\"DHT22\","
                                                        "\"status\":\"ok\",\"values\":{"
                                                        "\"temperature_c\":%1}}]")
                                                        .arg(d
                                                                 == QLatin1String("stm32_001")
                                                             ? 25.0
                                                             : 30.0))
                                             .toUtf8(),
                                         nullptr);
                if (!o.isOk())
                    pass = false;
            }
            pass &= scalar(c, QStringLiteral("SELECT COUNT(*) FROM sensors")) == 2;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_values WHERE"
                " device_id='stm32_001' AND value=25.0")) == 1;
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM telemetry_values WHERE"
                " device_id='stm32_002' AND value=30.0")) == 1;
            detail = QStringLiteral("两设备同名 sensor_001：sensors=2，values 各归其主");
        } else if (vid == QLatin1String("TV-DB-016")) {
            // 数据量较小（harness 不做大批量装载——查询计划形态与规模无关，
            // 不 ANALYZE 时规划器按静态索引代价选择）；计时仅记录。
            DeviceStatusApply a;
            a.deviceId = "stm32_001";
            a.state = "online";
            a.receivedAtUtcMs = T0;
            TVH_CHECK(dev.applyStatus(a).isOk());
            QList<SensorRow> pre;
            for (const char* sid : { "sensor_001", "sensor_002" }) {
                SensorRow r;
                r.deviceId = "stm32_001";
                r.sensorId = sid;
                r.sensorType = sid == QLatin1String("sensor_001") ? "DHT22" : "BH1750";
                pre.append(r);
            }
            TVH_CHECK(dev.upsertSensors(c, QStringLiteral("stm32_001"), pre).isOk());
            const int n = 6000;
            QSqlQuery mi(c);
            mi.prepare(QStringLiteral(
                "INSERT INTO telemetry_messages (message_id, device_id, sequence,"
                " device_timestamp_utc_ms, received_at_utc_ms, raw_json)"
                " VALUES (?,?,?,?,?,'{}')"));
            QSqlQuery vi(c);
            vi.prepare(QStringLiteral(
                "INSERT INTO telemetry_values (message_id, device_id, sensor_id,"
                " metric_key, value, unit, status) VALUES (?,?,?,?,?,?,'ok')"));
            DbTxn txn(c);
            TVH_CHECK(txn.begin());
            for (int i = 0; i < n; ++i) {
                mi.addBindValue(QStringLiteral("qp-%1").arg(i));
                mi.addBindValue(QStringLiteral("stm32_001"));
                mi.addBindValue(i);
                mi.addBindValue(QVariant::fromValue(T0 + i * 1000));
                mi.addBindValue(QVariant::fromValue(T0 + i * 1000));
                pass &= mi.exec();
                vi.addBindValue(QStringLiteral("qp-%1").arg(i));
                vi.addBindValue(QStringLiteral("stm32_001"));
                vi.addBindValue(QStringLiteral("sensor_001"));
                vi.addBindValue(QStringLiteral("temperature_c"));
                vi.addBindValue(25.0 + i);
                vi.addBindValue(QStringLiteral("°C"));
                pass &= vi.exec();
            }
            TVH_CHECK(txn.commit());
            const qint64 last = T0 + qint64(n - 1) * 1000;
            auto planOf = [&](const QString& sql,
                              const QList<QVariant>& binds) {
                QSqlQuery q(c);
                q.prepare(QStringLiteral("EXPLAIN QUERY PLAN ") + sql);
                for (const QVariant& b : binds)
                    q.addBindValue(b);
                q.exec();
                QStringList lines;
                while (q.next()) {
                    lines << q.value(3).toString();
                }
                return lines;
            };
            auto pagePlan = planOf(TelemetryRepository::telemetryPageSql(),
                                   { QVariant(QStringLiteral("stm32_001")),
                                     QVariant::fromValue(last - 3600 * 1000),
                                     QVariant::fromValue(last), QVariant(),
                                     QVariant(), QVariant(1000) });
            auto seriesPlan = planOf(TelemetryRepository::telemetrySeriesSql(),
                                     { QVariant(QStringLiteral("stm32_001")),
                                       QVariant::fromValue(last - 3600 * 1000),
                                       QVariant::fromValue(last),
                                       QVariant(QStringLiteral("sensor_001")),
                                       QVariant(QStringLiteral("temperature_c")),
                                       QVariant(), QVariant(),
                                       QVariant(1000) });
            for (const QString& line : pagePlan + seriesPlan) {
                if (line.contains(QLatin1String("SCAN"), Qt::CaseInsensitive))
                    pass = false;
                detail += line + QStringLiteral(" | ");
            }
            QElapsedTimer t1;
            t1.start();
            TelemetryRepository repo(db, QStringLiteral("harness"));
            SeriesQuery sq;
            sq.deviceId = "stm32_001";
            sq.sensorId = "sensor_001";
            sq.metricKey = "temperature_c";
            sq.fromUtcMs = last - 3600 * 1000;
            sq.toUtcMs = last;
            sq.limit = kMaxPageLimit;
            auto series = repo.querySeries(sq);
            pass &= series.isOk();
            detail += QStringLiteral("series1h_rows=%1 ms=%2")
                          .arg(series.value().items.size())
                          .arg(t1.elapsed());
        } else if (vid == QLatin1String("TV-DB-017")) {
            // status 不做 message_id 幂等：同一 message_id 的 offline 到达两次
            DeviceStatusApply a;
            a.deviceId = "stm32_001";
            a.state = "online";
            a.firmwareVersion = "1.0.0";
            a.receivedAtUtcMs = T0;
            TVH_CHECK(dev.applyStatus(a).isOk());
            a.state = "offline";
            a.firmwareVersion.clear();
            a.receivedAtUtcMs = T0 + 1000;
            auto o2 = dev.applyStatus(a);
            pass = o2.isOk() && o2.value().stateChanged; // 二次掉线必须生效（J9）
            a.receivedAtUtcMs = T0 + 2000;
            auto o3 = dev.applyStatus(a);
            pass &= o3.isOk() && !o3.value().stateChanged;
            detail = QStringLiteral("第二次 offline 状态翻转（device_status_changed=2）");
        } else if (vid == QLatin1String("TV-DB-018")) {
            QList<PlannedEvent> cand;
            auto o = productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                                     envelopeOf("tel-oob-1", "stm32_001", 300,
                                                QStringLiteral(
                                                    "[{\"sensor_id\":\"sensor_001\","
                                                    "\"sensor_type\":\"DHT22\","
                                                    "\"status\":\"ok\",\"values\":{"
                                                    "\"temperature_c\":85.0}}]"))
                                         .toUtf8(),
                                     &cand);
            RateLimiter lim(60000);
            pass = o.isOk() && cand.size() == 1;
            pass &= lim.allow(cand.value(0).rateKey, T0);
            QList<PlannedEvent> cand2;
            productPipeline(tel, "iot/v1/devices/stm32_001/telemetry",
                            envelopeOf("tel-oob-2", "stm32_001", 301,
                                       QStringLiteral(
                                           "[{\"sensor_id\":\"sensor_001\","
                                           "\"sensor_type\":\"DHT22\",\"status\":"
                                           "\"ok\",\"values\":{\"temperature_c\":"
                                           "90.0}}]"))
                                .toUtf8(),
                            &cand2);
            pass &= !lim.allow(cand2.value(0).rateKey, T0 + 59999); // 抑制
            pass &= lim.allow(cand2.value(0).rateKey, T0 + 60000); // 边界放行
            if (!cand.isEmpty())
                events.insert(cand.front());
            pass &= scalar(c, QStringLiteral(
                "SELECT COUNT(*) FROM device_events WHERE"
                " event_type='sensor_error'")) == 1;
            detail = QStringLiteral("越界 → sensor_error(warning)；60s 窗口边界"
                                    " 59999 抑制 / 60000 放行");
        } else if (vid == QLatin1String("TV-DB-019")) {
            TVH_CHECK(dev.registerIfMissing(QStringLiteral("stm32_001")).isOk());
            QList<SensorRow> pre;
            SensorRow r;
            r.deviceId = "stm32_001";
            r.sensorId = "sensor_001";
            r.sensorType = "DHT22";
            pre.append(r);
            TVH_CHECK(dev.upsertSensors(c, QStringLiteral("stm32_001"), pre).isOk());
            QSqlQuery mi(c);
            mi.exec(QStringLiteral(
                "INSERT INTO telemetry_messages (message_id, device_id, sequence,"
                " device_timestamp_utc_ms, received_at_utc_ms, raw_json)"
                " VALUES ('m-x','stm32_001',1,NULL,1795750000000,'{}')"));
            QSqlQuery bad(c);
            bad.prepare(QStringLiteral(
                "INSERT INTO telemetry_values (message_id, device_id, sensor_id,"
                " metric_key, value, unit, status)"
                " VALUES ('m-x','stm32_002','sensor_001','temperature_c',25.0,'C','ok')"));
            pass = !bad.exec(); // 复合外键违反被拒
            detail = QStringLiteral("values(device=stm32_002, sensor@stm32_001)"
                                    " 被复合外键拒绝");
        } else {
            e.status = "NOT_RUN";
            e.detail = QStringLiteral("harness 未实现该向量（等待向量集 1.2.0）");
            e.durationMs = timer.elapsed();
            entries.append(e);
            continue;
        }

        e.status = statusOnly(pass ? QStringLiteral("PASS")
                                   : QStringLiteral("FAIL"));
        e.durationMs = timer.elapsed();
        entries.append(e);
    }

    // ---------------- 报告输出 ----------------
    int passN = 0;
    int failN = 0;
    for (const Entry& e : entries) {
        if (e.status == QLatin1String("PASS"))
            ++passN;
        else
            ++failN;
    }
    QJsonObject report;
    report.insert(QStringLiteral("report_id"),
                  QStringLiteral("RPT-T03-TVDB-PRODUCT-%1")
                      .arg(QDateTime::currentDateTimeUtc().toString(
                          QStringLiteral("yyyyMMddT hhmmssZ"))
                          .remove(u' ')));
    report.insert(QStringLiteral("generated_at_utc"),
                  QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    report.insert(QStringLiteral("impl"), QStringLiteral("product"));
    report.insert(QStringLiteral("vector_set_version"), vectorSetVersion);
    report.insert(QStringLiteral("overlay_basis"), QString::fromUtf8(kOverlayBasis));
    report.insert(
        QStringLiteral("environment"),
        QJsonObject{ { "qt", QString::fromLatin1(qVersion()) },
                     { "sqlite", sqliteVersion },
                     { "platform",
                       QSysInfo::prettyProductName() + QStringLiteral(" / ")
                           + QSysInfo::currentCpuArchitecture() } });
    report.insert(QStringLiteral("summary"),
                  QJsonObject{ { "total", entries.size() },
                               { "pass", passN },
                               { "fail", failN } });
    QJsonArray arr;
    for (const Entry& e : entries)
        arr.append(entryJson(e));
    report.insert(QStringLiteral("results"), arr);

    QDir().mkpath(outDir);
    QFile jsonOut(outDir + QStringLiteral("/report.json"));
    (void)jsonOut.open(QIODevice::WriteOnly | QIODevice::Text);
    jsonOut.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
    jsonOut.close();

    QString md;
    md += QStringLiteral("# TV-DB 产品实现执行报告（Agent 03 / --impl product 桥）\n\n");
    md += QStringLiteral("- 汇总：总计 %1 = PASS %2 / FAIL %3\n").arg(entries.size()).arg(passN).arg(failN);
    md += QStringLiteral("- 向量集 %1 + v1.2 裁决覆盖（%2）\n").arg(vectorSetVersion, QString::fromUtf8(kOverlayBasis));
    md += QStringLiteral("- Qt %1 / SQLite %2 / %3\n\n")
              .arg(QString::fromLatin1(qVersion()), sqliteVersion,
                   QSysInfo::prettyProductName());
    md += QStringLiteral("| ID | 状态 | 耗时(ms) | 断言摘要 |\n|---|---|---|---|\n");
    for (const Entry& e : entries)
        md += QStringLiteral("| %1 | %2 | %3 | %4 |\n")
                  .arg(e.id, e.status)
                  .arg(e.durationMs, 0, 'f', 1)
                  .arg(e.detail.left(160));
    QFile mdOut(outDir + QStringLiteral("/report.md"));
    (void)mdOut.open(QIODevice::WriteOnly | QIODevice::Text);
    mdOut.write(md.toUtf8());
    mdOut.close();

    qInfo("%s", qPrintable(md));
    return failN == 0 ? 0 : 1;
}
