// MigrationRunner.h — schema 迁移执行器（DATABASE_SCHEMA v1.2 §6，冻结）。
//
// 语义：
//   - 版本闸门：PRAGMA user_version；空库初始化后 user_version = 1；
//     user_version ≥ 1 时跳过全部迁移（幂等）。
//   - 迁移前自动备份库文件（VACUUM INTO，文件名含 UTC 时间戳）；
//     备份失败 → 不迁移（安全第一）。
//   - 迁移在事务内逐语句执行；失败回滚、user_version 保持原值、报
//     db_write_failed（AppError 5002；对外事件 event_type=db_write_failed）。
//   - 迁移脚本位于 database/migrations/，命名 migration_00N_<slug>.sql；
//     每个脚本只升级一个版本（V1.0 仅 001）。
//
// 运行约束：迁移必须在应用启动期、任何工作线程使用连接之前执行（单线程窗口）。
#ifndef SIO_INFRA_DATABASE_MIGRATIONRUNNER_H
#define SIO_INFRA_DATABASE_MIGRATIONRUNNER_H

#include "common/AppError.h"
#include "common/Result.h"

#include <QHash>
#include <QSqlDatabase>
#include <QString>
#include <QtGlobal>

#include <optional>

namespace sio {

class DatabaseManager;

struct MigrationReport {
    int previousUserVersion = 0;
    int currentUserVersion = 0;
    bool migrated = false;              // 本次是否执行了迁移
    bool skippedByGate = false;         // 已 ≥ 目标版本 → 闸门跳过
    std::optional<QString> backupPath;  // 迁移时生成的备份文件（若有）
};

class MigrationRunner {
public:
    explicit MigrationRunner(DatabaseManager& db);

    // 执行到最新版本。失败返回 AppError{5002}（迁移失败）或 {5001}（打开失败）。
    Result<MigrationReport> runToLatest();

    // 供测试注入：以指定 SQL 为“迁移 N”。缺省读取 resources/migrations 内嵌脚本。
    void setMigrationForTest(int version, const QString& sql);
    // 供测试注入：目标最新版本（生产恒为 latestVersion()）。
    void setLatestForTest(int v) { m_latestForTest = v; }

    // 最新目标版本（当前 = 1）。
    static int latestVersion();

private:
    Result<MigrationReport> migrateFrom(int fromVersion);
    std::optional<QString> loadMigrationSql(int version) const;
    std::optional<QString> backupDatabase(QSqlDatabase& db, int currentVersion);

    DatabaseManager& m_db;
    QHash<int, QString> m_testMigrations;
    int m_latestForTest = 0; // 0 = 用 latestVersion()
};

} // namespace sio

#endif // SIO_INFRA_DATABASE_MIGRATIONRUNNER_H
