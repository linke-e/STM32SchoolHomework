// DatabaseManager.cpp — 连接/PRAGMA/写事务实现（依据见头文件）。
#include "infrastructure/database/DatabaseManager.h"

#include "infrastructure/logging/Logger.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlDriver>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QThreadStorage>
#include <QThreadStorage>
#include <QVariant>

#include <atomic>

namespace sio {

namespace {
constexpr const char* kDbSubsystem = "infra.db";

AppError openFailed(const QString& detail)
{
    return AppError(ErrorCode::DbOpenFailed,
                    QStringLiteral("数据库打开失败"),
                    QLatin1String(kDbSubsystem), true, detail);
}
AppError writeFailed(const QString& detail)
{
    return AppError(ErrorCode::DbWriteFailed,
                    QStringLiteral("数据库写入失败"),
                    QLatin1String(kDbSubsystem), true, detail);
}

QString errText(const QSqlError& e)
{
    return QStringLiteral("%1 | %2").arg(e.driverText(), e.databaseText());
}

QString threadTag()
{
    const QThread* t = QThread::currentThread();
    return QStringLiteral("%1-%2")
        .arg(t->objectName().isEmpty() ? QStringLiteral("thr") : t->objectName())
        .arg(qulonglong(t), 16);
}
} // namespace

// ---------------------------------------------------------------- ThreadConnections
ThreadConnections::~ThreadConnections()
{
    // 线程退出时析构（QThreadStorage）：此刻本线程的 QSqlDatabase 拷贝
    // 均已析构，注册表项可安全移除（Qt SQL 要求连接在其创建线程销毁）。
    for (auto it = names.begin(); it != names.end(); ++it)
        QSqlDatabase::removeDatabase(it.value());
}

namespace {
QThreadStorage<ThreadConnections*> g_threadConns;
} // namespace

ThreadConnections& threadConns()
{
    if (!g_threadConns.hasLocalData())
        g_threadConns.setLocalData(new ThreadConnections);
    return *g_threadConns.localData();
}

// 实例序号：连接名含实例 id，杜绝跨 DatabaseManager 实例的同名冲突
// （旧实例连接指向已删除的库文件却被新实例复用的缺陷，测试实证）。
static std::atomic<quint64> gInstanceSeq{0};

DatabaseManager::DatabaseManager(QString filePath)
    : m_filePath(std::move(filePath))
    , m_instanceId(gInstanceSeq.fetch_add(1) + 1)
{
    if (m_backupDir.isEmpty()) {
        const int slash = qMax(m_filePath.lastIndexOf(u'/'), m_filePath.lastIndexOf(u'\\'));
        m_backupDir = slash >= 0 ? m_filePath.left(slash) : QStringLiteral(".");
    }
    // CR-T03-7：启动即记录最终绝对库路径与进程工作目录。历史上「连接正常但
    // 不入库」的真因正是同一 exe 在不同 cwd 下打开了第二份 data/telemetry.db
    //（C:/Users/lt/data），当时的界面与日志都没有披露这一点。
    INFRA_LOG.info(QStringLiteral("数据库文件：%1（进程工作目录：%2）")
                       .arg(QFileInfo(m_filePath).absoluteFilePath(),
                            QDir::currentPath()));
}

DatabaseManager::~DatabaseManager()
{
    // 清理本实例在【当前线程】的连接（跨线程连接由该线程退出时的
    // QThreadStorage 析构统一清理——不可从其他线程 removeDatabase）。
    if (!g_threadConns.hasLocalData())
        return;
    auto& names = g_threadConns.localData()->names;
    for (auto it = names.begin(); it != names.end();) {
        if (it.key().first == m_instanceId) {
            QSqlDatabase::removeDatabase(it.value());
            it = names.erase(it);
        } else {
            ++it;
        }
    }
}

Result<QSqlDatabase> DatabaseManager::openStandalone(const QString& purpose)
{
    ensureParentDir();
    const QString key = QStringLiteral("standalone:") + purpose;
    const QString connName =
        QStringLiteral("standalone_%1_%2_%3")
            .arg(m_instanceId)
            .arg(purpose, threadTag());
    // 独立连接：本实例同名连接已存在则复用（迁移器会多次调用本函数；
    // 移除仍被使用的连接会使所有 QSqlDatabase 句柄失效）
    auto& names = threadConns().names;
    if (names.contains(qMakePair(m_instanceId, key))) {
        QSqlDatabase existing =
            QSqlDatabase::database(names.value(qMakePair(m_instanceId, key)), false);
        if (existing.isOpen())
            return Result<QSqlDatabase>::ok(existing);
        names.remove(qMakePair(m_instanceId, key));
    }
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
    db.setDatabaseName(m_filePath);
    if (!db.open())
        return Result<QSqlDatabase>::fail(
            openFailed(QStringLiteral("open(%1): %2").arg(m_filePath, errText(db.lastError()))));
    auto pragmas = applyPragmas(db, purpose);
    if (!pragmas.isOk())
        return Result<QSqlDatabase>::fail(pragmas.error());
    m_opened = true;
    threadConns().names.insert(qMakePair(m_instanceId, key), connName);
    return Result<QSqlDatabase>::ok(db);
}

Result<QSqlDatabase> DatabaseManager::connection(const QString& purpose)
{
    ensureParentDir();
    auto& names = threadConns().names;
    const QString connName =
        QStringLiteral("conn_%1_%2_%3")
            .arg(m_instanceId)
            .arg(purpose, threadTag());
    const auto key = qMakePair(m_instanceId, purpose);
    if (names.contains(key)) {
        QSqlDatabase existing = QSqlDatabase::database(names.value(key), false);
        if (existing.isOpen())
            return Result<QSqlDatabase>::ok(existing);
    }
    if (QSqlDatabase::contains(connName))
        QSqlDatabase::removeDatabase(connName);
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
    db.setDatabaseName(m_filePath);
    if (!db.open())
        return Result<QSqlDatabase>::fail(
            openFailed(QStringLiteral("open(%1): %2").arg(m_filePath, errText(db.lastError()))));
    auto pragmas = applyPragmas(db, purpose);
    if (!pragmas.isOk())
        return Result<QSqlDatabase>::fail(pragmas.error());
    m_opened = true;
    names.insert(key, connName);
    INFRA_LOG.info(QStringLiteral("db connection opened: %1 (thread %2)")
                       .arg(connName, threadTag()));
    return Result<QSqlDatabase>::ok(db);
}

Result<QSqlDatabase> DatabaseManager::applyPragmas(QSqlDatabase db, const QString& purpose)
{
    Q_UNUSED(purpose);
    struct Pragma { const char* sql; bool must; };
    const Pragma pragmas[] = {
        // DATABASE_SCHEMA §5 冻结决策
        { "PRAGMA journal_mode=WAL", true },
        { "PRAGMA synchronous=NORMAL", true },
        { "PRAGMA foreign_keys=ON", true },
        { "PRAGMA busy_timeout=5000", true },
    };
    for (const Pragma& p : pragmas) {
        QSqlQuery q(db);
        if (!q.exec(QLatin1String(p.sql))) {
            return Result<QSqlDatabase>::fail(openFailed(
                QStringLiteral("PRAGMA 失败 (%1): %2").arg(p.sql, errText(q.lastError()))));
        }
    }
    return Result<QSqlDatabase>::ok(db);
}

void DatabaseManager::ensureParentDir() const
{
    // 库文件父目录不存在时创建（冒烟实测：否则 SQLite 报 unable to open）
    const int slash = qMax(m_filePath.lastIndexOf(u'/'), m_filePath.lastIndexOf(u'\\'));
    if (slash > 0)
        QDir().mkpath(m_filePath.left(slash));
}

void DatabaseManager::checkpointOnExit()
{
    // 尽力而为：在任一仍打开的连接上执行 wal_checkpoint(TRUNCATE)。
    const QStringList names = QSqlDatabase::connectionNames();
    for (const QString& n : names) {
        QSqlDatabase db = QSqlDatabase::database(n, false);
        if (!db.isOpen())
            continue;
        QSqlQuery q(db);
        if (!q.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)")))
            INFRA_LOG.warn(QStringLiteral("wal_checkpoint failed on %1: %2")
                               .arg(n, errText(q.lastError())));
    }
}

// ---------------------------------------------------------------- DbTxn

DbTxn::DbTxn(QSqlDatabase db) : m_db(std::move(db)) {}

DbTxn::~DbTxn()
{
    if (m_active)
        rollback();
}

bool DbTxn::begin()
{
    if (m_begun)
        return m_active;
    QSqlQuery q(m_db);
    // IMMEDIATE：获取写锁后再执行写语句，避免 DEFERRED 升级冲突
    m_begun = q.exec(QStringLiteral("BEGIN IMMEDIATE"));
    m_active = m_begun;
    if (!m_begun)
        INFRA_LOG.warn(QStringLiteral("BEGIN IMMEDIATE failed: %1").arg(errText(q.lastError())));
    return m_active;
}

bool DbTxn::commit()
{
    if (!m_active)
        return false;
    QSqlQuery q(m_db);
    const bool ok = q.exec(QStringLiteral("COMMIT"));
    m_active = false;
    if (!ok)
        INFRA_LOG.error(QStringLiteral("COMMIT failed: %1").arg(errText(q.lastError())));
    return ok;
}

void DbTxn::rollback()
{
    if (!m_active)
        return;
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("ROLLBACK")); // 尽力而为（驱动可能已隐式回滚）
    m_active = false;
}

} // namespace sio
