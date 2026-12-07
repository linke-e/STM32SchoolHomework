// mqtt_minirepro.cpp — CR-T03-4 最小复现台（CR §4.2）：无 moc console 工程。
// 模式 A（现行 MqttService 用法）：QMqttClient 主线程构造 → 随 wrapper moveToThread
//   → queued invokeMethod connectToHost。预期：QSocketNotifier 告警 + 连不上。
// 模式 B（修复方向）：QMqttClient 在 worker 线程内构造/使用。预期：干净 connected。
// Broker = 进程内 QTcpServer 假 broker（收 CONNECT→回 CONNACK rc=0，记 SUBSCRIBE）。
// 编译（cl，无 moc）：见同目录 build_minirepro.bat。诊断资产，不入仓库。
#include <QCoreApplication>
#include <QHostAddress>
#include <QMetaObject>
#include <QtMqtt/qmqttclient.h>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>

#include <cstdio>
#include <atomic>

static std::atomic<int> g_pattern{0};   // 1=A 2=B
static std::atomic<bool> g_warned{false};

static void msgHandler(QtMsgType type, const QMessageLogContext&,
                       const QString& msg)
{
    if (msg.contains(QLatin1String("QSocketNotifier"))
        || msg.contains(QLatin1String("Timers cannot be"))
        || msg.contains(QLatin1String("Cannot create children"))) {
        if (!g_warned.exchange(true))
            std::printf("  [WARN-P%d] %s\n", g_pattern.load(),
                        msg.toUtf8().constData());
        g_warned.store(true); // 每模式至少标记一次
    } else {
        std::printf("  [P%d] %s\n", g_pattern.load(), msg.toUtf8().constData());
    }
}

// 假 broker：无 moc（仅覆写虚函数 + lambda 连接）
class FakeBroker : public QTcpServer {
public:
    std::atomic<int> connects{0};
    std::atomic<int> subscribes{0};
    std::atomic<bool> anyClient{false};

protected:
    void incomingConnection(qintptr fd) override
    {
        anyClient.store(true);
        auto* sock = new QTcpSocket(this);
        sock->setSocketDescriptor(fd);
        QObject::connect(sock, &QTcpSocket::disconnected, sock,
                         &QTcpSocket::deleteLater);
        QObject::connect(
            sock, &QTcpSocket::readyRead, sock, [this, sock]() {
                const QByteArray d = sock->readAll();
                if (!d.isEmpty() && (quint8(d[0]) & 0xF0) == 0x10) {
                    connects.fetch_add(1);
                    std::printf("  [BROKER] CONNECT 收到（第 %d 次）→ 回 CONNACK rc=0\n",
                                connects.load());
                    sock->write(QByteArrayLiteral("\x20\x02\x00\x00"));
                } else if (!d.isEmpty()
                           && (quint8(d[0]) & 0xF0) == 0x80) {
                    subscribes.fetch_add(1);
                    std::printf("  [BROKER] SUBSCRIBE 收到（第 %d 次）→ 回 SUBACK\n",
                                subscribes.load());
                    const quint8 idHi = static_cast<quint8>(d[2]);
                    const quint8 idLo = static_cast<quint8>(d[3]);
                    const char body[] = { '\x90', '\x03', static_cast<char>(idHi),
                                          static_cast<char>(idLo), '\x00' };
                    sock->write(body, 5);
                }
            });
    }
};

static QMqttClient* makeClient(const char* tag)
{
    auto* c = new QMqttClient();
    c->setHostname(QStringLiteral("127.0.0.1"));
    c->setPort(0); // 由调用方填充
    c->setUsername(QStringLiteral("smoke"));
    c->setKeepAlive(30);
    c->setProtocolVersion(QMqttClient::MQTT_3_1_1);
    c->setCleanSession(true);
    QObject::connect(c, &QMqttClient::connected, [tag, c]() {
        std::printf("  [%s] CONNECTED ✓\n", tag);
        c->subscribe(QStringLiteral("iot/v1/devices/+/telemetry"), 1);
    });
    QObject::connect(c, &QMqttClient::disconnected, [tag]() {
        std::printf("  [%s] disconnected\n", tag);
    });
    QObject::connect(
        c, &QMqttClient::errorChanged, c, [tag](QMqttClient::ClientError e) {
            std::printf("  [%s] error=%d\n", tag, int(e));
        });
    return c;
}

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    qInstallMessageHandler(msgHandler);

    FakeBroker broker;
    if (!broker.listen(QHostAddress::LocalHost)) {
        std::printf("broker listen failed\n");
        return 2;
    }
    const quint16 port = broker.serverPort();
    std::printf("fake broker @127.0.0.1:%u\n", unsigned(port));

    // ---------------- 模式 A（现行用法：主线程构造 → moveToThread） ----------------
    std::printf("== 模式 A：主线程构造 QMqttClient → moveToThread → queued connect ==\n");
    g_pattern.store(1);
    {
        struct Box : QObject {
            QMqttClient* client = nullptr;
        } * box = new Box();
        box->client = makeClient("A");
        box->client->setPort(port);
        QThread* th = QThread::create([]() {
            QEventLoop loop;
            QTimer::singleShot(8000, &loop, &QEventLoop::quit);
            loop.exec();
        });
        box->moveToThread(th);
        th->start();
        QMetaObject::invokeMethod(
            box,
            [box]() { std::printf("  [A] connectToHost（worker 线程）\n");
                      box->client->connectToHost(); },
            Qt::QueuedConnection);
        QTimer::singleShot(9000, &app, [th, box]() {
            th->quit();
            th->wait(3000);
            delete box;
            delete th;
        });
    }

    // ---------------- 模式 B（修复方向：worker 线程内构造） ----------------
    QTimer::singleShot(10000, &app, [&]() {
        std::printf("== 模式 B：QMqttClient 在 worker 线程内构造 ==\n");
        g_pattern.store(2);
        g_warned.store(false);
        QThread* th = QThread::create([port]() {
            QMqttClient* c = makeClient("B"); // 构造于本线程（亲和正确）
            c->setPort(port);
            std::printf("  [B] connectToHost（同线程）\n");
            c->connectToHost();
            QEventLoop loop;
            QTimer::singleShot(8000, &loop, &QEventLoop::quit);
            loop.exec();
            c->deleteLater();
        });
        th->start();
        QTimer::singleShot(19000, &app, [&]() {
            std::printf("== 结果：broker 见 CONNECT %d 次 / SUBSCRIBE %d 次 ==\n",
                        broker.connects.load(), broker.subscribes.load());
            app.quit();
        });
    });

    const int rc = app.exec();
    std::printf("done rc=%d\n", rc);
    return rc;
}
