// screenshot_tool.cpp — UI 演示抓图工具（ADR-0006 §3.4；默认不构建，开启
// SIO_BUILD_UI_TOOLS 后随 junction 配方 B 使用）。
//
// 目的：交付物"交互说明/截图"的生成器——以**真实页面组件**（6 个 Page +
// 自绘曲线）注入**演示数据**（SIMULATED，无网络/无真实 Broker），offscreen
// 渲染输出 PNG。产品代码不含任何演示桩；本工具仅存于 demo/ 目录。
//
// 用法：ui_screenshot_tool --out <目录> [--width 1180] [--height 760]
#include "business/CommandService.h"
#include "business/DeviceRegistry.h"
#include "business/EventsFeed.h"
#include "business/HistoryService.h"
#include "business/PageServices.h"
#include "business/TelemetryMonitor.h"
#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/DeviceRepository.h"
#include "infrastructure/database/EventRepository.h"
#include "infrastructure/database/MigrationRunner.h"
#include "infrastructure/database/TelemetryRepository.h"
#include "presentation/pages/CommandsPage.h"
#include "presentation/pages/DashboardPage.h"
#include "presentation/pages/DevicesPage.h"
#include "presentation/pages/EventsPage.h"
#include "presentation/pages/HistoryPage.h"
#include "presentation/pages/SettingsPage.h"
#include "presentation/theme/Theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QListWidget>
#include <QPalette>
#include <QPushButton>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

#include <tuple>

using namespace sio;

namespace {

// 发布桩：吞掉 publish（演示无 Broker）。
class DemoPublisher : public ICommandPublisher {
public:
    void publish(const QString&, const CommandRequest&) override {}
};

QDateTime demoNow()
{
    // 演示以真实时钟为基准：历史页"最近 1 小时"等预设窗口才能命中种子数据
    return QDateTime::currentDateTime();
}

TelemetryData makeTelemetry(const QString& deviceId, const QString& messageId,
                            qint64 receivedAtMs, double temperature,
                            double humidity, double lux,
                            bool humidityRejected)
{
    TelemetryData t;
    t.deviceId = deviceId;
    t.messageId = messageId;
    t.sequence = quint32(receivedAtMs / 5000);
    t.receivedAtUtc = QDateTime::fromMSecsSinceEpoch(receivedAtMs);
    t.deviceTimestampUtc = t.receivedAtUtc; // 演示：设备已 NTP 同步
    t.mcuUptimeMs = quint32(receivedAtMs / 1000);

    SensorData dht;
    dht.sensorId = QStringLiteral("sensor_001");
    dht.sensorType = QStringLiteral("DHT22");
    dht.status = QStringLiteral("ok");
    MetricValue temp;
    temp.key = QStringLiteral("temperature_c");
    temp.value = temperature;
    temp.unit = QStringLiteral("°C");
    dht.metrics.append(temp);
    if (!humidityRejected) {
        MetricValue hum;
        hum.key = QStringLiteral("humidity_rh");
        hum.value = humidity;
        hum.unit = QStringLiteral("%RH");
        dht.metrics.append(hum);
    } else {
        dht.rejectedMetricCount = 1; // 演示"无效"呈现（越界拒收，不画 0）
    }

    SensorData luxSensor;
    luxSensor.sensorId = QStringLiteral("sensor_002");
    luxSensor.sensorType = QStringLiteral("BH1750");
    luxSensor.status = QStringLiteral("ok");
    MetricValue luxValue;
    luxValue.key = QStringLiteral("illuminance_lux");
    luxValue.value = lux;
    luxValue.unit = QStringLiteral("lx");
    luxSensor.metrics.append(luxValue);

    t.sensors = { dht, luxSensor };
    return t;
}

void seedLiveState(TelemetryMonitor& monitor, EventsFeed& events)
{
    const QDateTime now = demoNow();
    const qint64 nowMs = now.toMSecsSinceEpoch();

    // 设备 1：在线（固件/RSSI 已知）
    DeviceStatus online;
    online.deviceId = QStringLiteral("stm32_001");
    online.state = QStringLiteral("online");
    online.firmwareVersion = QStringLiteral("1.0.0");
    online.wifiRssiDbm = -58;
    online.brokerConnected = true;
    online.receivedAtUtc = now;
    monitor.onStatus(online);

    // 设备 2：离线遗嘱（固件/RSSI 未知——optional/空串语义展示）
    DeviceStatus will;
    will.deviceId = QStringLiteral("stm32_002");
    will.state = QStringLiteral("offline");
    will.firmwareVersion = QString();
    will.wifiRssiDbm = std::nullopt;
    will.brokerConnected = false;
    will.receivedAtUtc = now.addSecs(-90);
    monitor.onStatus(will);

    // 遥测：120 个样本（5 s 周期）；最后一个样本湿度越界被拒收（"无效"演示）
    for (int i = 0; i < 120; ++i) {
        const qint64 tMs = nowMs - (119 - i) * 5000;
        const double phase = i / 12.0;
        const bool lastRejected = (i == 119);
        monitor.onTelemetry(makeTelemetry(
            QStringLiteral("stm32_001"),
            QStringLiteral("demo-telemetry-%1").arg(i, 4, 10, QLatin1Char('0')),
            tMs,
            24.5 + std::sin(phase) * 1.8,        // 温度 22.7–26.3
            55.0 + std::sin(phase * 0.7) * 6.0,  // 湿度 49–61
            qMax(0.0, 420.0 + std::sin(phase * 0.5) * 380.0), // 光照
            lastRejected));
    }
    // 120 个样本后湿度的最新有效值仍在序列中；最新样本湿度缺失 → 卡片"无效"

    // 设备 2 的最后遥测（更早，离线前）
    monitor.onTelemetry(makeTelemetry(
        QStringLiteral("stm32_002"), QStringLiteral("demo-telemetry-2-old"),
        nowMs - 180000, 21.0, 48.0, 120.0, false));

    // 事件流（注册表类型 + Qt 自建类型）
    DeviceEvent ev;
    ev.deviceId = QStringLiteral("stm32_001");
    ev.occurredAtUtc = now.addSecs(-300);
    ev.eventType = QStringLiteral("gateway_started");
    ev.severity = QStringLiteral("info");
    ev.message = QStringLiteral("firmware booted, mqtt connected");
    events.onEvent(ev);
    ev.occurredAtUtc = now.addSecs(-240);
    ev.eventType = QStringLiteral("uart_error_rate_high");
    ev.severity = QStringLiteral("warning");
    ev.message = QStringLiteral("12 frame errors in last 60s window");
    events.onEvent(ev);
    ev.occurredAtUtc = now.addSecs(-120);
    ev.eventType = QStringLiteral("stm32_heartbeat_lost");
    ev.severity = QStringLiteral("error");
    ev.message = QStringLiteral("no valid heartbeat for 30000 ms");
    events.onEvent(ev);
    ev.occurredAtUtc = now.addSecs(-60);
    ev.eventType = QStringLiteral("uart_error_rate_recovered");
    ev.severity = QStringLiteral("info");
    ev.message = QStringLiteral("frame error rate back to normal");
    events.onEvent(ev);
    ev.occurredAtUtc = now.addSecs(-30);
    ev.eventType = QStringLiteral("sensor_error");
    ev.severity = QStringLiteral("warning");
    ev.message = QStringLiteral("sensor_001 humidity_rh value out of range (rejected)");
    events.onEvent(ev);
}

void seedCommands(CommandService& commands)
{
    commands.brokerConnectedOf = []() { return true; };
    commands.deviceStateOf = [](const QString& deviceId) {
        return deviceId == QStringLiteral("stm32_001")
                   ? QStringLiteral("online")
                   : QStringLiteral("offline");
    };
    // 顺序：先终态再 pending——同设备存在 pending 时发送闸门禁用（SHOULD 冻结
    // 语义，闸门拦截后续发送正是其正确行为）
    const auto done = commands.sendSamplingInterval(QStringLiteral("stm32_001"), 5000);
    if (done.ok) {
        CommandResponse ok;
        ok.commandId = done.record.commandId;
        ok.result = QStringLiteral("success");
        ok.errorCode = 0;
        ok.message = QStringLiteral("ok");
        ok.applied = { { QStringLiteral("interval_ms"), 5000 } };
        commands.onResponse(ok);
    }
    const auto rej = commands.sendSamplingInterval(QStringLiteral("stm32_001"), 2000);
    if (rej.ok) {
        CommandResponse no;
        no.commandId = rej.record.commandId;
        no.result = QStringLiteral("rejected");
        no.errorCode = 1003;
        no.message = QStringLiteral("parameter out of range");
        commands.onResponse(no);
    }
    const auto to = commands.sendSamplingInterval(QStringLiteral("stm32_001"), 30000);
    if (to.ok) {
        CommandResponse tout; // infrastructure 本地超时同款呈现（timeout/1006）
        tout.commandId = to.record.commandId;
        tout.result = QStringLiteral("timeout");
        tout.errorCode = 1006;
        tout.message = QStringLiteral("Qt 本地超时判定（> 5000 ms，自发布起算）");
        commands.onResponse(tout);
    }
    // 最后留一条 pending（命令页：闸门禁用 + 等待中卡片演示）
    commands.sendSamplingInterval(QStringLiteral("stm32_001"), 10000);
}

// 历史库种子（供历史页/事件页查询/导出演示：近 2 小时 × 25 s 间隔）
void seedHistoryDb(DatabaseManager& db)
{
    const qint64 nowMs = demoNow().toMSecsSinceEpoch();

    // 事件种子（事件页历史查询演示；类型 = MQTT §6.1 注册表 + Qt 自建）
    {
        DeviceRepository devices(db, QStringLiteral("demo-seed"));
        devices.registerIfMissing(QStringLiteral("stm32_001"));
        EventRepository evRepo(db, QStringLiteral("demo-seed"));
        const std::initializer_list<std::tuple<const char*, const char*,
                                               const char*, qint64>>
            evs = {
                std::make_tuple("gateway_started", "info",
                                "firmware booted, mqtt connected", -600000),
                std::make_tuple("uart_error_rate_high", "warning",
                                "12 frame errors in last 60s window", -480000),
                std::make_tuple("stm32_heartbeat_lost", "error",
                                "no valid heartbeat for 30000 ms", -360000),
                std::make_tuple("uart_error_rate_recovered", "info",
                                "frame error rate back to normal", -240000),
                std::make_tuple("sensor_error", "warning",
                                "sensor_001 humidity_rh value out of range (rejected)",
                                -120000),
            };
        for (const auto& item : evs) {
            evRepo.insertMqttEvent(
                QStringLiteral("stm32_001"),
                QString::fromLatin1(std::get<0>(item)),
                QString::fromLatin1(std::get<1>(item)),
                QString::fromUtf8(std::get<2>(item)),
                nowMs + std::get<3>(item), QStringLiteral("{}"));
        }
    }

    for (int i = 0; i < 288; ++i) {
        TelemetryRepository repo(db, QStringLiteral("demo-seed"));
        const qint64 tMs = nowMs - (287 - i) * 25000;
        const double phase = i / 20.0;
        TelemetryData t = makeTelemetry(
            QStringLiteral("stm32_001"),
            QStringLiteral("demo-history-%1").arg(i, 4, 10, QLatin1Char('0')),
            tMs,
            24.5 + std::sin(phase) * 1.8,
            55.0 + std::sin(phase * 0.7) * 6.0,
            qMax(0.0, 420.0 + std::sin(phase * 0.5) * 380.0), false);
        t.deviceTimestampUtc = t.receivedAtUtc;
        repo.insertTelemetry(t, QStringLiteral("{}"), {});
    }
}

// 演示外壳：与 MainWindow 相同布局（导航 + 页面栈），供逐页抓图。
class DemoShell : public QWidget {
public:
    DemoShell(const PageServices& svc)
    {
        setWindowTitle(QStringLiteral("STM32 物联网数据采集上位机（演示数据渲染）"));
        resize(1180, 760);
        // 截图代表性：外壳底色=主题窗口色（plain QWidget 默认调色板否则偏冷灰）
        setAutoFillBackground(true);
        QPalette pal = palette();
        pal.setColor(QPalette::Window, theme::c(theme::kWindow));
        setPalette(pal);
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        nav = new QListWidget(this);
        nav->setFixedWidth(168);
        nav->setObjectName(QStringLiteral("navList"));
        nav->addItems(QStringList()
                      << QStringLiteral("仪表盘")
                      << QStringLiteral("设备")
                      << QStringLiteral("历史数据")
                      << QStringLiteral("命令")
                      << QStringLiteral("事件/告警")
                      << QStringLiteral("设置"));
        nav->setCurrentRow(0);
        theme::styleNavList(nav); // 主题配色由 theme.qss 提供（T-04R）
        stack = new QStackedWidget(this);
        stack->addWidget(new DashboardPage(svc, stack));
        stack->addWidget(new DevicesPage(svc, stack));
        stack->addWidget(new HistoryPage(svc, stack));
        stack->addWidget(new CommandsPage(svc, stack));
        stack->addWidget(new EventsPage(svc, stack));
        stack->addWidget(new SettingsPage(svc, stack));
        connect(nav, &QListWidget::currentRowChanged, stack,
                &QStackedWidget::setCurrentIndex);
        layout->addWidget(nav);
        layout->addWidget(stack, 1);
    }

    void drain(int ms)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < ms)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }

    QListWidget* nav = nullptr;
    QStackedWidget* stack = nullptr;
};

} // namespace

int main(int argc, char* argv[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QPA_FONTDIR", "C:/Windows/Fonts");
    QApplication app(argc, argv);
    theme::apply(&app); // 与产品同主题（T-04R）

    QCommandLineParser cli;
    cli.addHelpOption();
    QCommandLineOption outOpt(QStringLiteral("out"), QStringLiteral("PNG 输出目录"),
                              QStringLiteral("dir"));
    cli.addOption(outOpt);
    cli.process(app);
    const QString outDir = cli.value(outOpt).isEmpty()
                               ? QStringLiteral("screenshots")
                               : cli.value(outOpt);
    QDir().mkpath(outDir);

    // ---- 演示用例装配（无网络、无真实 Broker；临时库） ----
    QTemporaryDir tmp;
    DatabaseManager db(tmp.filePath(QStringLiteral("demo.db")));
    db.setBackupDir(tmp.path());
    MigrationRunner migration(db);
    auto mig = migration.runToLatest();
    if (!mig.isOk()) {
        qWarning("migration failed: %s", qPrintable(mig.error().toString()));
        return 1;
    }

    TelemetryMonitor monitor;
    DeviceRegistry registry(monitor);
    EventsFeed events;
    HistoryService history(db);
    DemoPublisher publisher;
    CommandService commands(&publisher);
    ConnectionState connection;

    seedLiveState(monitor, events);
    seedCommands(commands);
    seedHistoryDb(db);
    connection.setConnected(true); // 演示态（截图均标注 SIMULATED）

    MqttConfig demoConfig;
    demoConfig.host = QStringLiteral("127.0.0.1");
    demoConfig.port = 1883;
    demoConfig.clientIdPrefix = QStringLiteral("desktop");

    PageServices svc{
        monitor, registry, events, commands, history, connection,
        [&demoConfig]() -> const MqttConfig& { return demoConfig; },
        [&db]() -> const AppConfig& {
            // 演示：全量配置仅用于设置页展示（DB 路径为临时目录）
            static AppConfig cached = [&db]() {
                AppConfig cfg;
                cfg.mqtt.host = QStringLiteral("127.0.0.1");
                cfg.mqtt.port = 1883;
                cfg.mqtt.clientIdPrefix = QStringLiteral("desktop");
                cfg.databasePath = db.filePath();
                return cfg;
            }();
            return cached;
        },
        [](const MqttConfig&) { return true; }, // 演示：重连为无操作
        [](const MqttConfig&, QString*) { return true; }, // 演示：保存为无操作
    };

    // 与 AppContext 相同的结果回填接线（commandsReady → applyHistory；
    // devicesReady/sensorsReady → DeviceRegistry DB 基线合并）
    QObject::connect(&history, &HistoryService::commandsReady,
                     [&commands](int, const CommandsResult& result) {
                         if (result.ok)
                             commands.applyHistory(result.page.items);
                     });
    QObject::connect(&history, &HistoryService::devicesReady,
                     [&registry](int, const DeviceListResult& result) {
                         if (result.ok)
                             registry.applyDbDevices(result.rows);
                     });
    QObject::connect(&history, &HistoryService::sensorsReady,
                     [&registry](int, const SensorListResult& result) {
                         if (result.ok)
                             registry.applyDbSensors(result.deviceId, result.rows);
                     });

    DemoShell shell(svc);
    shell.show();
    shell.drain(800);

    const QStringList names = {
        QStringLiteral("01_dashboard"),
        QStringLiteral("02_devices"),
        QStringLiteral("03_history"),
        QStringLiteral("04_commands"),
        QStringLiteral("05_events"),
        QStringLiteral("06_settings"),
    };
    for (int i = 0; i < names.size(); ++i) {
        shell.nav->setCurrentRow(i);
        shell.drain(600); // 异步查询回填 + 首绘
        const QString path = QDir(outDir).filePath(names[i] + QStringLiteral(".png"));
        const QPixmap pm = shell.stack->grab();
        pm.save(path, "PNG");
        qInfo("saved %s", qPrintable(path));
    }

    // 历史页/事件页触发一次真实查询后再各抓一张（曲线 + 表格 + 分页）
    auto clickQuery = [&shell](int pageIndex) {
        const QList<QPushButton*> buttons =
            shell.stack->widget(pageIndex)->findChildren<QPushButton*>();
        for (QPushButton* b : buttons) {
            if (b->text() == QStringLiteral("查询")) {
                b->click();
                return;
            }
        }
    };
    shell.nav->setCurrentRow(2);
    shell.drain(300);
    clickQuery(2);
    shell.drain(1200);
    shell.stack->grab().save(QDir(outDir).filePath(
        QStringLiteral("03_history_queried.png")), "PNG");
    qInfo("saved 03_history_queried.png");

    shell.nav->setCurrentRow(4);
    shell.drain(300);
    clickQuery(4);
    shell.drain(1200);
    shell.stack->grab().save(QDir(outDir).filePath(
        QStringLiteral("05_events_queried.png")), "PNG");
    qInfo("saved 05_events_queried.png");

    qInfo("done");
    return 0;
}
