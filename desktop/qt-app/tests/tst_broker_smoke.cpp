// tst_broker_smoke.cpp — CR-T03-4 §4.5 判据：真实 CONNACK 级握手冒烟档。
//
// 进程内 QTcpServer 假 broker（MQTT 3.1.1 最小语义：CONNECT→CONNACK rc=0、
// SUBSCRIBE→SUBACK、PINGREQ→PINGRESP）+ QProcess 启动真实 qt_app.exe
// （--config 注入隔离 ini 指向本假 broker；SIO_SMOKE_MS=33000 覆盖
// keepAlive=15s 的两个 ping 周期）。
//
// PASS 判据（对齐 CR §5.1 的 SIMULATED 等价档）：
//   ① broker 收到 CONNECT ≥1 且已回 CONNACK；
//   ② 收到 SUBSCRIBE ≥4（4 过滤器订阅完成）且已回 SUBACK；
//   ③ 收到 PINGREQ ≥2（连接跨 ≥2 个 keepalive 周期保持，无断开循环）；
//   ④ qt_app 干净退出 rc=0；
//   ⑤ 全程无 QSocketNotifier / 跨线程 Timers 告警。
// 任何一条不满足 → rc=1。
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QDateTime>
#include <QHostAddress>
#include <QPointer>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <atomic>
#include <cstdio>

namespace {

class FakeSocket : public QTcpSocket {
public:
    explicit FakeSocket(QObject* parent) : QTcpSocket(parent) {}
};

// CR-T03-7：本档发布一条遥测，验证「收到 → 入库」端到端可见（事故判据）。
QByteArray g_smokeMsgId;

class FakeBroker : public QTcpServer {
public:
    std::atomic<int> connects{0};
    std::atomic<int> subscribes{0};
    std::atomic<int> pingreqs{0};
    std::atomic<bool> warned{false};
    std::atomic<bool> published{false};
    QHash<FakeSocket*, QByteArray> m_rx; // per-socket 帧重组缓冲

    // CR-T03-7 判据 ⑥：订阅完成后由 broker 主动发布一条 QoS1 遥测，
    // 用于验证「连接+订阅正常 → 收到 → 入库」全链（原判据只验握手）。
    static QByteArray encodeFrame(quint8 header, const QByteArray& body)
    {
        QByteArray out;
        out.append(char(header));
        int len = body.size();
        do {
            quint8 b = quint8(len % 128);
            len /= 128;
            if (len > 0)
                b |= 0x80;
            out.append(char(b));
        } while (len > 0);
        out.append(body);
        return out;
    }

    void publishTelemetry(FakeSocket* sock)
    {
        const QByteArray topic =
            QByteArrayLiteral("iot/v1/devices/stm32_001/telemetry");
        QByteArray payload;
        payload += QByteArrayLiteral("{\"schema_version\":\"1.0\",\"message_id\":\"");
        payload += g_smokeMsgId;
        payload += QByteArrayLiteral(
            "\",\"device_id\":\"stm32_001\",\"timestamp_utc_ms\":1796647000000,"
            "\"gateway_uptime_ms\":1000,\"type\":\"telemetry\","
            "\"data\":{\"sequence\":1,\"mcu_uptime_ms\":2,\"sensors\":["
            "{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\","
            "\"status\":\"ok\",\"values\":{\"temperature_c\":25.0}}]}}");
        QByteArray body;
        body.append(char((topic.size() >> 8) & 0xFF));
        body.append(char(topic.size() & 0xFF));
        body.append(topic);
        body.append(char(0));
        body.append(char(1)); // packet id = 1（QoS1）
        body.append(payload);
        sock->write(encodeFrame(0x32, body));
        std::printf("[BROKER] PUBLISH telemetry（message_id=%s）→ 客户端\n",
                    g_smokeMsgId.constData());
    }

protected:
    // MQTT 3.1.1 分帧：fixed header (type/flags 1B + remaining length varint
    // 1–4B) + payload。TCP 粘包/半包下逐帧解析（CR-T03-4 判据修正：粘包的
    // 4×SUBSCRIBE 曾被按首字节计为 0/1）。
    void feedFrame(FakeSocket* sock, const QByteArray& chunk)
    {
        std::printf("[BROKER] raw read %lld bytes: %s\n",
                    static_cast<long long>(chunk.size()),
                    chunk.toHex(' ').constData());
        m_rx[sock] += chunk;
        while (true) {
            const QByteArray& buf = m_rx[sock];
            if (buf.size() < 2)
                break;
            int lenBytes = 0;
            int remaining = 0;
            int multiplier = 1;
            for (int i = 1; i < buf.size() && i <= 4; ++i) {
                const quint8 b = quint8(buf.at(i));
                remaining += (b & 0x7F) * multiplier;
                multiplier *= 128;
                lenBytes = i;
                if (!(b & 0x80))
                    break;
            }
            const quint8 b4 = quint8(buf.at(lenBytes));
            if (b4 & 0x80)
                break; // varint 未完
            const int total = 1 + lenBytes + remaining;
            if (buf.size() < total)
                break; // 帧未齐
            const QByteArray frame = buf.left(total);
            m_rx[sock].remove(0, total);

            const quint8 type = quint8(frame.at(0)) & 0xF0;
            if (type == 0x10) { // CONNECT
                ++connects;
                std::printf("[BROKER] CONNECT #%d -> CONNACK rc=0\n",
                            connects.load());
                sock->write(QByteArrayLiteral("\x20\x02\x00\x00"));
            } else if (type == 0x80) { // SUBSCRIBE（0x82 & 0xF0 = 0x80；帧内取 packet id）
                ++subscribes;
                std::printf("[BROKER] SUBSCRIBE #%d -> SUBACK\n", subscribes.load());
                const char idHi = frame.at(2);
                const char idLo = frame.at(3);
                const char suback[] = { '\x90', '\x03', idHi, idLo, '\x00' };
                sock->write(suback, 5);
                // 4 个过滤器订阅完成后再投递（避免订阅前发布被丢弃）
                if (subscribes.load() >= 4 && !published.exchange(true)) {
                    QPointer<FakeSocket> alive(sock);
                    QTimer::singleShot(300, this, [this, alive]() {
                        if (alive)
                            publishTelemetry(alive);
                    });
                }
            } else if (type == 0xC0) { // PINGREQ
                ++pingreqs;
                std::printf("[BROKER] PINGREQ #%d -> PINGRESP\n", pingreqs.load());
                sock->write(QByteArrayLiteral("\xD0\x00"));
            } else if (type == 0xE0) { // DISCONNECT
                std::printf("[BROKER] DISCONNECT 收到（客户端主动断开）\n");
            }
        }
    }

    void incomingConnection(qintptr fd) override
    {
        auto* sock = new FakeSocket(this);
        sock->setSocketDescriptor(fd);
        QObject::connect(sock, &QTcpSocket::disconnected, sock, [sock]() {
            std::printf("[BROKER] client disconnected\n");
        });
        QObject::connect(sock, &QTcpSocket::disconnected, sock,
                         &QObject::deleteLater);
        QObject::connect(sock, &QTcpSocket::readyRead, sock, [this, sock]() {
            feedFrame(sock, sock->readAll());
        });
    }
};

std::atomic<bool> g_qtWarnings{false}; // 消息处理器需访问 → 文件级全局

} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    // Qt 侧告警（跨线程违例族）→ 记为失败（CR §5.1 判据 ⑤）
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext&,
                              const QString& msg) {
        if (msg.contains(QLatin1String("QSocketNotifier"))
            || msg.contains(QLatin1String("Timers cannot be"))
            || msg.contains(QLatin1String("Cannot create children")))
            g_qtWarnings.store(true);
        std::fprintf(stderr, "QT: %s\n", qUtf8Printable(msg));
    });

    const QString appExe = QStringLiteral(SIO_QT_APP_EXE);
    const QString workDir =
        QCoreApplication::applicationDirPath() + QStringLiteral("/broker_smoke");
    QDir().mkpath(workDir);

    // ---- 假 broker（随机可用端口） ----
    FakeBroker broker;
    if (!broker.listen(QHostAddress::LocalHost)) {
        std::fprintf(stderr, "FAIL: broker listen failed\n");
        return 2;
    }
    const quint16 port = broker.serverPort();
    std::printf("[SMOKE] fake broker @127.0.0.1:%u\n", unsigned(port));

    // ---- 隔离 ini（keepAlive 15s → 33s 窗覆盖 ≥2 个 ping 周期） ----
    // CR-T03-7：DB 用**绝对路径**注入，使判据不依赖 database.path 的相对解析
    // 规则（AppConfig 已把相对路径锚定到 exe 目录）。查询同一路径取行数。
    const QString appDbPath =
        QDir::fromNativeSeparators(workDir + QStringLiteral("/data.db"));
    const QString iniPath = workDir + QStringLiteral("/qt-app.ini");
    {
        QString ini;
        ini += QStringLiteral("[broker]\nhost=127.0.0.1\nport=%1\n"
                              "clientIdPrefix=brokersmoke\nkeepAliveSec=15\n\n")
                   .arg(port);
        ini += QStringLiteral("[reconnect]\ninitialMs=500\nmultiplier=2\n"
                              "maxMs=2000\n\n");
        ini += QStringLiteral("[database]\npath=%1\n\n").arg(appDbPath);
        ini += QStringLiteral("[command]\ntimeoutMs=5000\n\n");
        ini += QStringLiteral("[logging]\nlevel=info\nfile=\n");
        QFile f(iniPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::fprintf(stderr, "FAIL: cannot write ini\n");
            return 2;
        }
        f.write(ini.toUtf8());
    }

    // CR-T03-7 判据 ⑥：唯一 message_id（跨运行不重复，避免幂等跳过）
    g_smokeMsgId = QByteArrayLiteral("smoke-")
                   + QByteArray::number(QDateTime::currentMSecsSinceEpoch());

    // ---- 启动 qt_app（SIO_SMOKE_MS=33000：≥2 个 keepalive 周期） ----
    QProcess appProc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("SIO_SMOKE_MS"), QStringLiteral("33000"));
    appProc.setProcessEnvironment(env);
    appProc.setProgram(appExe);
    appProc.setArguments({ QStringLiteral("--config"), iniPath });
    appProc.setWorkingDirectory(QCoreApplication::applicationDirPath());
    // 捕获 qt_app 侧日志（默认管道不读会被吞，定位 connected/订阅链路必需）
    appProc.setStandardErrorFile(workDir + QStringLiteral("/app.err.txt"));
    appProc.setStandardOutputFile(workDir + QStringLiteral("/app.out.txt"));
    QElapsedTimer wall;
    wall.start();
    appProc.start();
    if (!appProc.waitForStarted(8000)) {
        std::fprintf(stderr, "FAIL: qt_app 未能启动：%s\n",
                     qUtf8Printable(appProc.errorString()));
        return 2;
    }

    std::atomic<bool> done{false};
    std::atomic<int> appRc{-1};
    QObject::connect(&appProc, &QProcess::finished,
                     [&](int code, QProcess::ExitStatus st) {
                         std::printf("[SMOKE] qt_app 退出 rc=%d (%s)\n", code,
                                     st == QProcess::NormalExit ? "normal"
                                                                : "crash");
                         appRc.store(code);
                         done.store(true);
                     });
    QTimer::singleShot(50000, &app, [&]() {
        std::fprintf(stderr, "FAIL: 超时未退出，强制终止\n");
        appProc.kill();
        done.store(true);
    });

    // 事件驱动等待（保持假 broker / QProcess 事件处理）
    QElapsedTimer wait;
    wait.start();
    while (!done.load() && wait.elapsed() < 50000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
    if (!done.load()) {
        std::fprintf(stderr, "FAIL: 等待循环超时\n");
        appProc.kill();
        appProc.waitForFinished(5000);
        appRc.store(appProc.exitCode());
    }

    // ---- CR-T03-7 判据 ⑥：发布的那条遥测必须"收到并入库" ----
    int msgRows = -1;
    int valueRows = -1;
    {
        const QString connName = QStringLiteral("smoke_verify");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        connName);
            db.setDatabaseName(appDbPath);
            if (db.open()) {
                QSqlQuery q(db);
                q.prepare(QStringLiteral(
                    "SELECT (SELECT COUNT(*) FROM telemetry_messages"
                    "        WHERE message_id = ?),"
                    "       (SELECT COUNT(*) FROM telemetry_values"
                    "        WHERE message_id = ?)"));
                q.addBindValue(QString::fromUtf8(g_smokeMsgId));
                q.addBindValue(QString::fromUtf8(g_smokeMsgId));
                if (q.exec() && q.next()) {
                    msgRows = q.value(0).toInt();
                    valueRows = q.value(1).toInt();
                } else {
                    std::fprintf(stderr, "WARN: 入库断言查询失败：%s\n",
                                 qUtf8Printable(q.lastError().text()));
                }
                q.finish();
                db.close();
            } else {
                std::fprintf(stderr, "WARN: 无法打开 app DB %s：%s\n",
                             qUtf8Printable(db.databaseName()),
                             qUtf8Printable(db.lastError().text()));
            }
        }
        QSqlDatabase::removeDatabase(connName);
    }

    // ---- 判定（CR §5 判据 ①②③④⑤ + CR-T03-7 ⑥） ----
    const bool c1 = broker.connects.load() >= 1;
    const bool c2 = broker.subscribes.load() >= 4;
    const bool c3 = broker.pingreqs.load() >= 2;
    const bool c4 = done.load() && appRc.load() == 0;
    const bool c5 = !g_qtWarnings.load();
    const bool c6 = msgRows == 1 && valueRows == 1;

    std::printf("[SMOKE] 判定：CONNECT=%d(需≥1) SUBSCRIBE=%d(需≥4) "
                "PINGREQ=%d(需≥2) app_rc=%d(需0) 跨线程告警=%s(需无) "
                "入库 msg=%d 行=%d(需 1/1)\n",
                broker.connects.load(), broker.subscribes.load(),
                broker.pingreqs.load(), appRc.load(),
                g_qtWarnings.load() ? "有" : "无", msgRows, valueRows);

    // 附 qt_app 侧日志（诊断 connected/订阅链路）
    {
        QFile errF(workDir + QStringLiteral("/app.err.txt"));
        if (errF.open(QIODevice::ReadOnly)) {
            const QByteArray body = errF.readAll().left(4000);
            std::printf("--- qt_app stderr ---\n%s\n----------------------\n",
                        body.constData());
        }
    }

    const bool pass = c1 && c2 && c3 && c4 && c5 && c6;
    std::printf("[SMOKE] %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
