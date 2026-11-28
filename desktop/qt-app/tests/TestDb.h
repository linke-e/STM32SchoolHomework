// TestDb.h — 测试公用：临时库 + 迁移（每个用例独立临时目录）。
#ifndef SIO_TESTS_TESTDB_H
#define SIO_TESTS_TESTDB_H

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/database/MigrationRunner.h"

#include <QTemporaryDir>

namespace sio::test {

struct TestDb {
    QTemporaryDir dir;
    DatabaseManager db;
    MigrationRunner migration;

    TestDb()
        : db(makePath("t.db"))
        , migration(db)
    {}
    ~TestDb() { db.checkpointOnExit(); }

    QString path(const QString& name) const { return dir.filePath(name); }
    QString makePath(const QString& name) const { return dir.filePath(name); }

    // 初始化到 user_version=1（断言成功；绝大多数用例的前置）。
    bool initMigrated(QString* err = nullptr)
    {
        auto r = migration.runToLatest();
        if (!r.isOk()) {
            qWarning("initMigrated failed: %s",
                     qPrintable(r.error().toString()));
            if (err)
                *err = r.error().toString();
        }
        return r.isOk();
    }
};

} // namespace sio::test

#endif // SIO_TESTS_TESTDB_H
