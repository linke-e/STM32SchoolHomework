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
#include <QHostAddress>
#include <QProcess>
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

class FakeBroker : public QTcpServer {
public:
    std::atomic<int> connects{0};
    std::atomic<int> subscribes{0};
    std::atomic<int> pingreqs{0};
    std::atomic<bool> warned{false};
    QHash<FakeSocket*, QByteArray> m_rx; // per-socket 帧重组缓冲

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
    const QString iniPath = workDir + QStringLiteral("/qt-app.ini");
    {
        QString ini;
        ini += QStringLiteral("[broker]\nhost=127.0.0.1\nport=%1\n"
                              "clientIdPrefix=brokersmoke\nkeepAliveSec=15\n\n")
                   .arg(port);
        ini += QStringLiteral("[reconnect]\ninitialMs=500\nmultiplier=2\n"
                              "maxMs=2000\n\n");
        ini += QStringLiteral("[database]\npath=broker_smoke/data.db\n\n");
        ini += QStringLiteral("[command]\ntimeoutMs=5000\n\n");
        ini += QStringLiteral("[logging]\nlevel=info\nfile=\n");
        QFile f(iniPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            std::fprintf(stderr, "FAIL: cannot write ini\n");
            return 2;
        }
        f.write(ini.toUtf8());
    }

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

    // ---- 判定（CR §5 判据 ①②③④⑤） ----
    const bool c1 = broker.connects.load() >= 1;
    const bool c2 = broker.subscribes.load() >= 4;
    const bool c3 = broker.pingreqs.load() >= 2;
    const bool c4 = done.load() && appRc.load() == 0;
    const bool c5 = !g_qtWarnings.load();

    std::printf("[SMOKE] 判定：CONNECT=%d(需≥1) SUBSCRIBE=%d(需≥4) "
                "PINGREQ=%d(需≥2) app_rc=%d(需0) 跨线程告警=%s(需无)\n",
                broker.connects.load(), broker.subscribes.load(),
                broker.pingreqs.load(), appRc.load(),
                g_qtWarnings.load() ? "有" : "无");

    // 附 qt_app 侧日志（诊断 connected/订阅链路）
    {
        QFile errF(workDir + QStringLiteral("/app.err.txt"));
        if (errF.open(QIODevice::ReadOnly)) {
            const QByteArray body = errF.readAll().left(4000);
            std::printf("--- qt_app stderr ---\n%s\n----------------------\n",
                        body.constData());
        }
    }

    const bool pass = c1 && c2 && c3 && c4 && c5;
    std::printf("[SMOKE] %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
