// DatabaseManager.h — SQLite 连接与 PRAGMA 管理（DATABASE_SCHEMA v1.2 §5/§6）。
//
// 冻结决策（§5）：
//   journal_mode=WAL、synchronous=NORMAL、foreign_keys=ON、busy_timeout=5000。
//   QSqlDatabase 连接按线程创建、连接名包含线程标识，不跨线程共享（AGENTS.md 强制）。
//
// 用法：
//   DatabaseManager 为主对象（可跨线程持有，仅调用其 const/文档化方法）；
//   每个需要访问数据库的线程调用 connection() 获取本线程专属连接——
//   连接按 (线程指针, purpose) 创建并缓存于 QThreadStorage，线程退出时自动移除
//   （QSqlDatabase 连接必须在创建它的线程内销毁，Qt SQL 要求）。
//
// 线程约束（必须遵守，测试覆盖）：
//   - 任何线程不得把 QSqlDatabase 值传给其他线程使用；
//   - UI 线程只允许带 LIMIT 的短查询（DATABASE_SCHEMA §7），
//     历史大查询/导出由业务层放到工作线程。
#ifndef SIO_INFRA_DATABASE_DATABASEMANAGER_H
#define SIO_INFRA_DATABASE_DATABASEMANAGER_H

#include "common/AppError.h"
#include "common/Result.h"

#include <QSqlDatabase>
#include <QString>
#include <QtGlobal>

#include <QHash>
#include <QPair>

namespace sio {

class DatabaseManager {
public:
    explicit DatabaseManager(QString filePath);
    ~DatabaseManager();

    DatabaseManager(const DatabaseManager&) = delete;
    DatabaseManager& operator=(const DatabaseManager&) = delete;

    const QString& filePath() const { return m_filePath; }

    // 数据库主文件是否已被本进程打开过（含迁移）。仅信息性。
    bool opened() const { return m_opened; }

    // 当前线程专属连接（含 PRAGMA 初始化）。purpose 仅用于连接命名/日志，
    // 同线程同 purpose 复用同一连接。
    // 失败返回 AppError{5001 db_open_failed}。
    Result<QSqlDatabase> connection(const QString& purpose);

    // 迁移备份目录（VACUUM INTO 副本输出位置，默认与库文件同目录）。
    void setBackupDir(const QString& dir) { m_backupDir = dir; }
    const QString& backupDir() const { return m_backupDir; }

    // 供迁移器使用：独立一次性连接（不进入线程池；迁移在主线程启动期执行）。
    // 失败返回 AppError{5001}。
    Result<QSqlDatabase> openStandalone(const QString& purpose);

    // 关闭时对 WAL 做一次 checkpoint(TRUNCATE)（尽力而为，失败仅告警）。
    // 必须在所有连接关闭后由主线程调用一次（通常在应用退出路径）。
    void checkpointOnExit();

private:
    Result<QSqlDatabase> applyPragmas(QSqlDatabase db, const QString& purpose);
    void ensureParentDir() const;

    QString m_filePath;
    QString m_backupDir;
    quint64 m_instanceId = 0; // 连接名去重（实例级）
    bool m_opened = false;
};

// 每线程连接名注册表：QThreadStorage 保证连接在其创建线程退出时统一
// removeDatabase（Qt SQL 约束）；键 = (DatabaseManager 实例 id, purpose)。
class ThreadConnections {
public:
    ~ThreadConnections();
    QHash<QPair<quint64, QString>, QString> names;
};

// 取当前线程的注册表（惰性创建）。
ThreadConnections& threadConns();

// 写事务 RAII：BEGIN IMMEDIATE / COMMIT / ROLLBACK（原始 SQL 控制，避免
// QSqlDatabase::transaction 的 DEFERRED 事务在多写者下升级死锁）。
// 析构时未提交 → ROLLBACK（异常安全）。
class DbTxn {
public:
    explicit DbTxn(QSqlDatabase db);
    ~DbTxn();

    DbTxn(const DbTxn&) = delete;
    DbTxn& operator=(const DbTxn&) = delete;

    bool begin();                      // 失败即不可用（busy 超时后仍失败）
    bool commit();
    void rollback();
    bool active() const { return m_active; }

private:
    QSqlDatabase m_db;
    bool m_begun = false;
    bool m_active = false;
};

} // namespace sio

#endif // SIO_INFRA_DATABASE_DATABASEMANAGER_H
