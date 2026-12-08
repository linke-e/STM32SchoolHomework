// tst_resubscribe.cpp — CR-T03-8 判据（SIMULATED）：重连后订阅未获 SUBACK 时必须
// 被发现、告警并重连重订阅，直到确认；确认恢复后必须重新收到并入库消息。
//
// 场景（进程内 QTcpServer 假 Broker + 真实 qt_app.exe）：
//   连接#1：CONNACK → SUBACK → 发布 telemetry#1（应入库）
//   t=3 s ：Broker 主动断开 socket（模拟网络中断）
//   连接#2：CONNACK，但**不回复 SUBSCRIBE**（模拟「订阅请求丢失/订阅未生效」）
//   → 应用在 5 s 确认超时后必须告警「订阅未确认」并断开重连
//   连接#3：CONNACK → SUBACK → 发布 telemetry#2（应入库）
//
// PASS 判据：
//   ① CONNECT ≥3（首连 + 断线重连 + 订阅未确认触发的重连）
//   ② 第 2 次连接出现过「被忽略的 SUBSCRIBE」（ignoredRound）
//   ③ app 库 telemetry_messages=2（恢复后确实重新入库）
//   ④ app 日志出现「订阅未确认」（逐过滤器状态），且其后出现「订阅已完成」
//   ⑤ qt_app rc=0、全程无跨线程 Qt 告警
//   ⑥ 重连全程 UNSUBSCRIBE=0（根因回归：旧订阅析构不得取消刚建立的新订阅）
// 反证：去掉 SUBACK 确认超时（不启动 m_subscribeTimer）→ ③④ 必 FAIL。
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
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

QElapsedTimer* g_t0 = nullptr; // 帧级时间线（取证用）
static qint64 msNow() { return g_t0 ? g_t0->elapsed() : 0; }

class FakeSocket : public QTcpSocket {
public:
    explicit FakeSocket(QObject* parent) : QTcpSocket(parent) {}
};

class FakeBroker : public QTcpServer {
public:
    std::atomic<int> connects{0};
    std::atomic<int> subscribes{0};
    std::atomic<int> subacks{0};
    std::atomic<int> unsubscribes{0}; // CR-T03-8 取证：重连后是否收到 UNSUBSCRIBE
    std::atomic<bool> ignoredRound{false};
    std::atomic<int> published{0};
    QHash<FakeSocket*, QByteArray> m_rx;
    QList<QPointer<FakeSocket>> m_socks; // 连接断开后对象由 deleteLater 释放 → 用 QPointer 防悬垂
    QHash<FakeSocket*, bool> m_publishedOnConn;
    bool ignoreSubs = false; // 当前连接是否忽略 SUBSCRIBE（连接#2）

    static QByteArray frame(quint8 header, const QByteArray& body)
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
        const QByteArray topic = QByteArrayLiteral("iot/v1/devices/stm32_001/telemetry");
        const QByteArray msgId =
            QByteArrayLiteral("cr8-") + QByteArray::number(++published)
            + QByteArrayLiteral("-")
            + QByteArray::number(QDateTime::currentMSecsSinceEpoch());
        QByteArray payload;
        payload += QByteArrayLiteral("{\"schema_version\":\"1.0\",\"message_id\":\"");
        payload += msgId;
        payload += QByteArrayLiteral(
            "\",\"device_id\":\"stm32_001\",\"timestamp_utc_ms\":1796710000000,"
            "\"gateway_uptime_ms\":1000,\"type\":\"telemetry\","
            "\"data\":{\"sequence\":1,\"mcu_uptime_ms\":2,\"sensors\":["
            "{\"sensor_id\":\"sensor_001\",\"sensor_type\":\"DHT22\","
            "\"status\":\"ok\",\"values\":{\"temperature_c\":25.0}}]}}");
        QByteArray body;
        body.append(char((topic.size() >> 8) & 0xFF));
        body.append(char(topic.size() & 0xFF));
        body.append(topic);
        body.append(char(0));
        body.append(char(char(published.load())));
        body.append(payload);
        sock->write(frame(0x32, body));
        std::printf("[BROKER] PUBLISH #%d msg_id=%s\n", int(published.load()),
                    msgId.constData());
    }

    void dropAll()
    {
        for (const QPointer<FakeSocket>& s : m_socks) {
            if (!s)
                continue;
            std::printf("[BROKER] 主动断开客户端 socket（模拟网络中断）\n");
            s->abort();
        }
        m_socks.clear();
        m_rx.clear();
        m_publishedOnConn.clear();
    }

    void feed(FakeSocket* sock, const QByteArray& chunk)
    {
        m_rx[sock] += chunk;
        while (true) {
            QByteArray& buf = m_rx[sock];
            if (buf.size() < 2)
                break;
            int lenBytes = 0;
            int remaining = 0;
            int mult = 1;
            for (int i = 1; i < buf.size() && i <= 4; ++i) {
                const quint8 b = quint8(buf.at(i));
                remaining += (b & 0x7F) * mult;
                mult *= 128;
                lenBytes = i;
                if (!(b & 0x80))
                    break;
            }
            const int total = 1 + lenBytes + remaining;
            if (buf.size() < total)
                break;
            const QByteArray fr = buf.left(total);
            buf.remove(0, total);
            const quint8 type = quint8(fr.at(0)) & 0xF0;
            if (type == 0x10) {
                const int n = ++connects;
                ignoreSubs = (n == 2);
                m_publishedOnConn[sock] = false;
                std::printf("[T+%lldms] [BROKER] CONNECT #%d -> CONNACK%s\n",
                            (long long)msNow(), n,
                            ignoreSubs ? "（本连接将忽略 SUBSCRIBE）" : "");
                sock->write(QByteArrayLiteral("\x20\x02\x00\x00"));
            } else if (type == 0x80) {
                ++subscribes;
                if (ignoreSubs) {
                    ignoredRound.store(true);
                    std::printf("[BROKER] SUBSCRIBE #%d 被故意忽略（不回 SUBACK）\n",
                                subscribes.load());
                    continue;
                }
                ++subacks;
                const char idHi = fr.at(2);
                const char idLo = fr.at(3);
                const char suback[] = { '\x90', '\x03', idHi, idLo, '\x01' };
                sock->write(suback, 5);
                std::printf("[T+%lldms] [BROKER] SUBSCRIBE #%d -> SUBACK(QoS1)\n",
                            (long long)msNow(), subscribes.load());
                if (!m_publishedOnConn.value(sock, true)) {
                    m_publishedOnConn[sock] = true;
                    QPointer<FakeSocket> alive(sock);
                    QTimer::singleShot(300, this, [this, alive]() {
                        if (alive)
                            publishTelemetry(alive);
                    });
                }
            } else if (type == 0xA0) { // UNSUBSCRIBE
                ++unsubscribes;
                std::printf("[T+%lldms] [BROKER] UNSUBSCRIBE #%d 收到（%s）\n",
                            (long long)msNow(), unsubscribes.load(),
                            fr.mid(4, fr.size() - 4).constData());
                const char idHi = fr.at(2);
                const char idLo = fr.at(3);
                const char unsuback[] = { '\xB0', '\x02', idHi, idLo };
                sock->write(unsuback, 4);
            } else if (type == 0xC0) {
                sock->write(QByteArrayLiteral("\xD0\x00"));
            }
        }
    }

    void incomingConnection(qintptr fd) override
    {
        auto* sock = new FakeSocket(this);
        sock->setSocketDescriptor(fd);
        m_socks.append(sock);
        QObject::connect(sock, &QObject::destroyed, this, [this, sock]() {
            m_socks.removeAll(sock);
        });
        QObject::connect(sock, &QTcpSocket::disconnected, sock,
                         &QObject::deleteLater);
        QObject::connect(sock, &QTcpSocket::readyRead, sock, [this, sock]() {
            feed(sock, sock->readAll());
        });
    }
};

std::atomic<bool> g_qtWarnings{false};

} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    qInstallMessageHandler([](QtMsgType, const QMessageLogContext&,
                              const QString& msg) {
        if (msg.contains(QLatin1String("QSocketNotifier"))
            || msg.contains(QLatin1String("Timers cannot be"))
            || msg.contains(QLatin1String("Cannot create children")))
            g_qtWarnings.store(true);
        std::fprintf(stderr, "QT: %s\n", qUtf8Printable(msg));
    });

    QElapsedTimer timeline;
    timeline.start();
    g_t0 = &timeline;

    const QString appExe = QStringLiteral(SIO_QT_APP_EXE);
    const QString workDir =
        QCoreApplication::applicationDirPath() + QStringLiteral("/resubscribe");
    QDir().mkpath(workDir);
    const QString dbPath =
        QDir::fromNativeSeparators(workDir + QStringLiteral("/data.db"));
    const QString logPath =
        QDir::fromNativeSeparators(workDir + QStringLiteral("/app.log"));
    for (const QString& p : { dbPath, logPath })
        QFile::remove(p);

    FakeBroker broker;
    if (!broker.listen(QHostAddress::LocalHost)) {
        std::fprintf(stderr, "FAIL: broker listen failed\n");
        return 2;
    }
    const quint16 port = broker.serverPort();

    const QString iniPath = workDir + QStringLiteral("/qt-app.ini");
    {
        QString ini;
        ini += QStringLiteral("[broker]\nhost=127.0.0.1\nport=%1\n"
                              "clientIdPrefix=resub\nkeepAliveSec=15\n\n")
                   .arg(port);
        ini += QStringLiteral("[reconnect]\ninitialMs=500\nmultiplier=2\n"
                              "maxMs=2000\n\n");
        ini += QStringLiteral("[database]\npath=%1\n\n").arg(dbPath);
        ini += QStringLiteral("[command]\ntimeoutMs=5000\n\n");
        ini += QStringLiteral("[logging]\nlevel=info\nfile=%1\n").arg(logPath);
        QFile f(iniPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::fprintf(stderr, "FAIL: cannot write ini\n");
            return 2;
        }
        f.write(ini.toUtf8());
    }

    QProcess appProc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("SIO_SMOKE_MS"), QStringLiteral("30000"));
    appProc.setProcessEnvironment(env);
    appProc.setProgram(appExe);
    appProc.setArguments({ QStringLiteral("--config"), iniPath });
    appProc.setWorkingDirectory(QCoreApplication::applicationDirPath());
    appProc.setStandardOutputFile(workDir + QStringLiteral("/app.out.txt"));
    appProc.setStandardErrorFile(workDir + QStringLiteral("/app.err.txt"));
    appProc.start();
    if (!appProc.waitForStarted(8000)) {
        std::fprintf(stderr, "FAIL: qt_app 未能启动\n");
        return 2;
    }

    // t=3 s 断开客户端（连接#1 已完成订阅并入库 1 条）
    QTimer::singleShot(3000, &broker, [&broker]() { broker.dropAll(); });

    std::atomic<bool> done{false};
    std::atomic<int> appRc{-1};
    QObject::connect(&appProc, &QProcess::finished, [&](int code, QProcess::ExitStatus) {
        appRc.store(code);
        done.store(true);
    });
    QTimer::singleShot(70000, &app, [&]() {
        std::fprintf(stderr, "FAIL: 超时\n");
        appProc.kill();
        done.store(true);
    });
    QElapsedTimer wait;
    wait.start();
    while (!done.load() && wait.elapsed() < 70000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    if (!done.load()) {
        appProc.kill();
        appProc.waitForFinished(5000);
        appRc.store(appProc.exitCode());
    }
    broker.dropAll();

    // ---- 查库 / 查日志 ----
    int rows = -1;
    {
        const QString cn = QStringLiteral("cr8_verify");
        {
            QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), cn);
            db.setDatabaseName(dbPath);
            if (db.open()) {
                QSqlQuery q(db);
                if (q.exec(QStringLiteral(
                        "SELECT COUNT(*) FROM telemetry_messages"))
                    && q.next())
                    rows = q.value(0).toInt();
                db.close();
            } else {
                std::fprintf(stderr, "WARN: 打不开 app 库：%s\n",
                             qUtf8Printable(db.lastError().text()));
            }
        }
        QSqlDatabase::removeDatabase(cn);
    }
    QStringList log;
    {
        QFile f(logPath);
        if (f.open(QIODevice::ReadOnly))
            log = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    }
    int warnIdx = -1;
    int lastDoneIdx = -1;
    int doneCount = 0;
    QStringList relevant;
    for (int i = 0; i < log.size(); ++i) {
        const QString& l = log.at(i);
        if (l.contains(QStringLiteral("订阅未确认"))) {
            warnIdx = i;
            relevant << l;
        }
        if (l.contains(QStringLiteral("订阅已完成"))) {
            ++doneCount;
            lastDoneIdx = i;
            relevant << l;
        }
        if (l.contains(QStringLiteral("等待 SUBACK 确认")))
            relevant << l;
    }

    const bool c1 = broker.connects.load() >= 3;
    const bool c2 = broker.ignoredRound.load();
    const bool c3 = rows == 2;
    // ⑥ 根因回归：重连期间不得出现「旧订阅析构误取消新订阅」的 UNSUBSCRIBE
    const bool c6 = broker.unsubscribes.load() == 0;
    const bool c4 = warnIdx >= 0 && lastDoneIdx > warnIdx;
    const bool c5 = done.load() && appRc.load() == 0 && !g_qtWarnings.load();

    std::printf("[RESUB] 判定：CONNECT=%d(需≥3) 忽略过SUBSCRIBE=%s(需是) "
                "入库行=%d(需2) 告警后完成=%s(需是) UNSUBSCRIBE=%d(需0) "
                "rc=%d 告警=%s\n",
                broker.connects.load(), c2 ? "是" : "否", rows,
                (warnIdx >= 0 && lastDoneIdx > warnIdx) ? "是" : "否",
                broker.unsubscribes.load(), appRc.load(),
                g_qtWarnings.load() ? "有" : "无");
    std::printf("[RESUB] SUBSCRIBE 总次数=%d，SUBACK=%d，UNSUBSCRIBE=%d，PUBLISH=%d\n",
                broker.subscribes.load(), broker.subacks.load(),
                broker.unsubscribes.load(), broker.published.load());
    std::printf("--- 订阅相关日志 ---\n");
    for (const QString& l : relevant)
        std::printf("%s\n", qUtf8Printable(l));
    std::printf("--- app.err 尾部 ---\n");
    {
        QFile f(workDir + QStringLiteral("/app.err.txt"));
        if (f.open(QIODevice::ReadOnly))
            std::printf("%s\n", f.readAll().right(1200).constData());
    }
    const bool pass = c1 && c2 && c3 && c4 && c5 && c6;
    std::printf("[RESUB] %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
