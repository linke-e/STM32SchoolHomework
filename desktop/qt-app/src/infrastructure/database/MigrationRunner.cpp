// MigrationRunner.cpp — 迁移执行实现（依据见头文件）。
#include "infrastructure/database/MigrationRunner.h"

#include "infrastructure/database/DatabaseManager.h"
#include "infrastructure/logging/Logger.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>

// 静态库资源去重：qrc 对象无外部符号引用会被链接器裁剪，
// Q_INIT_RESOURCE 产生引用使其保留（须在全局命名空间）。
void initInfraMigrationResource()
{
    Q_INIT_RESOURCE(infra_migrations);
}

namespace sio {

namespace {
constexpr const char* kSubsystem = "infra.db.migration";
constexpr const char* kMig001Path = ":/migrations/migration_001_initial.sql";

// 逐语句切分：尊重单引号字符串与 SQL 注释（-- 行注释、/* */ 块注释），
// 语句以 ';' 结尾。迁移脚本均为受控资产，此切分器按 SQLite 方言的充分子集实现。
QStringList splitStatements(const QString& sql)
{
    QStringList out;
    QString cur;
    enum State { Normal, LineComment, BlockComment, SingleQuote } state = Normal;
    for (qsizetype i = 0; i < sql.size(); ++i) {
        const QChar c = sql.at(i);
        const QChar next = i + 1 < sql.size() ? sql.at(i + 1) : QChar();
        switch (state) {
        case Normal:
            if (c == u'-' && next == u'-') {
                state = LineComment;
                cur += c;
                continue;
            }
            if (c == u'/' && next == u'*') {
                state = BlockComment;
                cur += c;
                continue;
            }
            if (c == u'\'') {
                state = SingleQuote;
                cur += c;
                continue;
            }
            if (c == u';') {
                const QString trimmed = cur.trimmed();
                if (!trimmed.isEmpty())
                    out.append(trimmed);
                cur.clear();
                continue;
            }
            cur += c;
            break;
        case LineComment:
            cur += c;
            if (c == u'\n')
                state = Normal;
            break;
        case BlockComment:
            cur += c;
            if (c == u'*' && next == u'/') {
                cur += next;
                ++i;
                state = Normal;
            }
            break;
        case SingleQuote:
            cur += c;
            if (c == u'\'') {
                // '' 为转义引号
                if (next == u'\'') {
                    cur += next;
                    ++i;
                } else {
                    state = Normal;
                }
            }
            break;
        }
    }
    const QString tail = cur.trimmed();
    if (!tail.isEmpty())
        out.append(tail);
    return out;
}

AppError migFailed(const QString& detail)
{
    return AppError(ErrorCode::DbWriteFailed, // DATABASE_SCHEMA §6：迁移失败报 db_write_failed
                    QStringLiteral("数据库迁移失败"),
                    QLatin1String(kSubsystem), false, detail);
}
} // namespace

MigrationRunner::MigrationRunner(DatabaseManager& db) : m_db(db) {}

int MigrationRunner::latestVersion()
{
    return 1;
}

namespace {
int effectiveLatest(int injected)
{
    return injected > 0 ? injected : 1;
}
} // namespace

void MigrationRunner::setMigrationForTest(int version, const QString& sql)
{
    m_testMigrations.insert(version, sql);
}

std::optional<QString> MigrationRunner::loadMigrationSql(int version) const
{
    ::initInfraMigrationResource();
    if (m_testMigrations.contains(version))
        return m_testMigrations.value(version);
    if (version == 1) {
        // 注：一行式 `QFile f(QLatin1String(kConstPtr))` 触发 MSVC 19.52（preview）
        // 解析缺陷（C2228，误判对象类型），两步构造规避（已隔离复现）。
        const QLatin1String path(kMig001Path);
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
            return std::nullopt;
        return QString::fromUtf8(f.readAll());
    }
    return std::nullopt;
}

std::optional<QString> MigrationRunner::backupDatabase(QSqlDatabase& db,
                                                       int currentVersion)
{
    const QString stamp =
        QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddThhmmssZ"));
    const QString path = QStringLiteral("%1/%2.backup-%3-v%4.sqlite")
                             .arg(m_db.backupDir(),
                                  QFileInfo(m_db.filePath()).fileName(),
                                  stamp)
                             .arg(currentVersion);
    QSqlQuery q(db);
    // VACUUM INTO 产出一致的快照副本（SQLite ≥3.27；驱动实测见 O3 记录）
    if (!q.exec(QStringLiteral("VACUUM INTO '%1'").arg(path))) {
        INFRA_LOG.error(QStringLiteral("迁移前备份失败: %1").arg(q.lastError().databaseText()));
        return std::nullopt;
    }
    INFRA_LOG.info(QStringLiteral("迁移前备份完成: %1").arg(path));
    return path;
}

Result<MigrationReport> MigrationRunner::runToLatest()
{
    auto conn = m_db.openStandalone(QStringLiteral("migration"));
    if (!conn.isOk())
        return Result<MigrationReport>::fail(conn.error());
    QSqlDatabase db = conn.value();

    MigrationReport report;
    QSqlQuery uv(db);
    if (!uv.exec(QStringLiteral("PRAGMA user_version")) || !uv.next())
        return Result<MigrationReport>::fail(migFailed(
            QStringLiteral("读取 user_version 失败: %1").arg(uv.lastError().databaseText())));
    report.previousUserVersion = uv.value(0).toInt();
    report.currentUserVersion = report.previousUserVersion;
    uv.finish(); // 独立连接复用：VACUUM INTO 前不得有活动语句

    if (report.previousUserVersion >= effectiveLatest(m_latestForTest)) {
        report.skippedByGate = true;
        INFRA_LOG.info(QStringLiteral("迁移闸门：user_version=%1 ≥ 目标 %2，跳过")
                           .arg(report.previousUserVersion)
                           .arg(latestVersion()));
        return Result<MigrationReport>::ok(report);
    }

    for (int v = report.previousUserVersion + 1;
         v <= effectiveLatest(m_latestForTest); ++v) {
        auto one = migrateFrom(v - 1);
        if (!one.isOk())
            return Result<MigrationReport>::fail(one.error());
        report.backupPath = one.value().backupPath;
        report.migrated = true; // 缺陷修复：runToLatest 未回填 migrated 标志
    }

    QSqlQuery uv2(db);
    if (!uv2.exec(QStringLiteral("PRAGMA user_version")) || !uv2.next())
        return Result<MigrationReport>::fail(migFailed(
            QStringLiteral("复核 user_version 失败")));
    report.currentUserVersion = uv2.value(0).toInt();
    return Result<MigrationReport>::ok(report);
}

Result<MigrationReport> MigrationRunner::migrateFrom(int fromVersion)
{
    const int target = fromVersion + 1;
    auto sql = loadMigrationSql(target);
    if (!sql)
        return Result<MigrationReport>::fail(migFailed(
            QStringLiteral("迁移脚本 migration_%1 不存在").arg(target, 3, 10, QLatin1Char('0'))));

    auto conn = m_db.openStandalone(QStringLiteral("migration"));
    if (!conn.isOk())
        return Result<MigrationReport>::fail(conn.error());
    QSqlDatabase db = conn.value();

    // 迁移前备份（失败 → 不迁移）
    auto backup = backupDatabase(db, fromVersion);
    if (!backup)
        return Result<MigrationReport>::fail(migFailed(QStringLiteral("迁移前备份失败")));

    const QStringList statements = splitStatements(*sql);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("BEGIN IMMEDIATE")))
        return Result<MigrationReport>::fail(migFailed(
            QStringLiteral("开启迁移事务失败: %1").arg(q.lastError().databaseText())));

    for (const QString& stmt : statements) {
        if (!q.exec(stmt)) {
            const QString detail = QStringLiteral(
                "迁移 %1 的语句执行失败（已回滚，user_version 保持 %2）: %3 | 语句: %4")
                                       .arg(target)
                                       .arg(fromVersion)
                                       .arg(q.lastError().databaseText(), stmt.left(120));
            QSqlQuery rb(db);
            rb.exec(QStringLiteral("ROLLBACK")); // 尽力而为（可能已隐式回滚）
            INFRA_LOG.error(detail);
            return Result<MigrationReport>::fail(migFailed(detail));
        }
    }
    if (!q.exec(QStringLiteral("COMMIT")))
        return Result<MigrationReport>::fail(migFailed(
            QStringLiteral("迁移事务提交失败: %1").arg(q.lastError().databaseText())));

    MigrationReport rep;
    rep.previousUserVersion = fromVersion;
    rep.currentUserVersion = target;
    rep.migrated = true;
    rep.backupPath = backup;
    INFRA_LOG.info(QStringLiteral("迁移 %1 → %2 完成").arg(fromVersion).arg(target));
    return Result<MigrationReport>::ok(rep);
}

} // namespace sio
