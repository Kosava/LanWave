#include "ChatHistory.h"
#include "JsonStore.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

namespace bc {

static QString needleFor(const QJsonObject &e) {
    return (e.value("text").toString() + '\n' + e.value("author").toString()).toLower();
}
static QString toText(const QJsonObject &e) { return QString::fromUtf8(QJsonDocument(e).toJson(QJsonDocument::Compact)); }
static QJsonObject fromText(const QString &s) { return QJsonDocument::fromJson(s.toUtf8()).object(); }
static QVariant orNull(const QString &s) { return s.isEmpty() ? QVariant() : QVariant(s); }

static bool run(QSqlQuery &q) {
    if (q.exec()) return true;
    qWarning("LanWave: greška istorije: %s", qPrintable(q.lastError().text()));
    return false;
}

static QString legacyPath(const QString &db) {
    const QFileInfo fi(db);
    return fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".json"));
}

ChatHistoryManager::ChatHistoryManager(const QString &databasePath)
    : m_path(databasePath), m_connection("lanwave-" + QUuid::createUuid().toString(QUuid::Id128)) {
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    bool fresh = !QFile::exists(m_path);
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    m_db.setDatabaseName(m_path);
    if (!open()) {
        m_db.close();
        const QString mark = ".ostecen-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz");
        if (QFile::rename(m_path, m_path + mark)) {
            for (const char *side : {"-wal", "-shm"})
                if (QFile::exists(m_path + side)) QFile::rename(m_path + side, m_path + mark + side);
            qWarning("LanWave: neispravna istorija je sačuvana kao %s", qPrintable(m_path + mark));
            fresh = true;
        }
        if (!open()) {
            qWarning("LanWave: istorija neće biti sačuvana (%s)", qPrintable(m_db.lastError().text()));
            m_db.close();
            m_db.setDatabaseName(QStringLiteral(":memory:"));
            open();
            fresh = false;
        }
    }
    if (fresh) importJson();
}

ChatHistoryManager::~ChatHistoryManager() {
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connection);
}

bool ChatHistoryManager::open() {
    if (!m_db.open()) return false;
    const QString name = m_db.databaseName();
    if (name != QLatin1String(":memory:"))
        QFile::setPermissions(name, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QSqlQuery q(m_db);
    for (const char *sql : {
             "PRAGMA busy_timeout=2000", "PRAGMA journal_mode=WAL", "PRAGMA synchronous=NORMAL", "PRAGMA secure_delete=ON",
             "CREATE TABLE IF NOT EXISTS rooms(scope TEXT NOT NULL, room TEXT NOT NULL, display TEXT, PRIMARY KEY(scope, room))",
             "CREATE TABLE IF NOT EXISTS messages(seq INTEGER PRIMARY KEY AUTOINCREMENT, scope TEXT NOT NULL, "
             "room TEXT NOT NULL, mid TEXT, sender TEXT, ts TEXT, needle TEXT, entry TEXT NOT NULL)",
             "CREATE INDEX IF NOT EXISTS messages_room ON messages(scope, room, seq)",
             "CREATE UNIQUE INDEX IF NOT EXISTS messages_mid ON messages(scope, room, mid) WHERE mid IS NOT NULL",
             "PRAGMA user_version=1"})
        if (!q.exec(QLatin1String(sql))) return false;
    return q.exec("PRAGMA quick_check(1)") && q.next() && q.value(0).toString() == QLatin1String("ok");
}

void ChatHistoryManager::importJson() {
    const QString json = legacyPath(m_path);
    if (!QFile::exists(json)) return;
    const QJsonObject root = loadJson(json, JsonRoot::Object).object();
    if (root.isEmpty()) return;
    bool ok = m_db.transaction();
    const QJsonObject channels = root.value("channels").toObject(), priv = root.value("private").toObject();
    for (auto it = channels.begin(); ok && it != channels.end(); ++it)
        for (const auto &v : it.value().toArray()) ok = ok && append("channel", it.key(), it.key(), v.toObject());
    for (auto it = priv.begin(); ok && it != priv.end(); ++it) {
        const QJsonObject room = it.value().toObject();
        for (const auto &v : room.value("messages").toArray())
            ok = ok && append("private", it.key(), room.value("display_name").toString(it.key()), v.toObject());
    }
    if (ok && m_db.commit()) QFile::rename(json, json + ".uvezeno");
    else m_db.rollback();   // stari fajl ostaje netaknut
}

void ChatHistoryManager::removeImportedCopy() { QFile::remove(legacyPath(m_path) + ".uvezeno"); }

QJsonArray ChatHistoryManager::messages(const QString &scope, const QString &room, int limit) const {
    QSqlQuery q(m_db);
    q.prepare("SELECT entry FROM (SELECT seq, entry FROM messages WHERE scope=? AND room=? ORDER BY seq DESC LIMIT ?) ORDER BY seq");
    q.addBindValue(scope);
    q.addBindValue(room);
    q.addBindValue(limit);
    QJsonArray out;
    if (run(q)) while (q.next()) out.append(fromText(q.value(0).toString()));
    return out;
}

bool ChatHistoryManager::append(const QString &scope, const QString &room, const QString &displayName, const QJsonObject &e) {
    QSqlQuery r(m_db);
    r.prepare("INSERT INTO rooms(scope, room, display) VALUES(?,?,?) ON CONFLICT(scope, room) DO UPDATE SET display=excluded.display");
    r.addBindValue(scope);
    r.addBindValue(room);
    r.addBindValue(displayName);
    if (!run(r)) return false;
    QSqlQuery q(m_db);
    q.prepare("INSERT OR IGNORE INTO messages(scope, room, mid, sender, ts, needle, entry) VALUES(?,?,?,?,?,?,?)");
    q.addBindValue(scope);
    q.addBindValue(room);
    q.addBindValue(orNull(e.value("mid").toString()));
    q.addBindValue(orNull(e.value("sender").toString()));
    q.addBindValue(e.value("timestamp").toString());
    q.addBindValue(needleFor(e));
    q.addBindValue(toText(e));
    return run(q) && q.numRowsAffected() == 1;
}

bool ChatHistoryManager::contains(const QString &scope, const QString &room, const QString &mid) const {
    if (mid.isEmpty()) return false;
    QSqlQuery q(m_db);
    q.prepare("SELECT 1 FROM messages WHERE scope=? AND room=? AND mid=?");
    q.addBindValue(scope);
    q.addBindValue(room);
    q.addBindValue(mid);
    return run(q) && q.next();
}

bool ChatHistoryManager::patch(const QString &scope, const QString &room, const QString &mid, const QJsonObject &changes,
                               const QString &sender) {
    if (mid.isEmpty()) return false;
    QSqlQuery q(m_db);
    q.prepare("SELECT seq, sender, entry FROM messages WHERE scope=? AND room=? AND mid=?");
    q.addBindValue(scope);
    q.addBindValue(room);
    q.addBindValue(mid);
    if (!run(q) || !q.next()) return false;
    if (!sender.isEmpty() && q.value(1).toString() != sender) return false;
    const auto seq = q.value(0);
    QJsonObject e = fromText(q.value(2).toString());
    q.finish();
    if (e.value("deleted").toBool()) return false;
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        if (it.value().isNull()) e.remove(it.key());
        else e.insert(it.key(), it.value());
    }
    QSqlQuery u(m_db);
    u.prepare("UPDATE messages SET entry=?, needle=? WHERE seq=?");
    u.addBindValue(toText(e));
    u.addBindValue(needleFor(e));
    u.addBindValue(seq);
    return run(u);
}

void ChatHistoryManager::clear(const QString &scope, const QString &room) {
    for (const char *sql : {"DELETE FROM messages WHERE scope=? AND room=?", "DELETE FROM rooms WHERE scope=? AND room=?"}) {
        QSqlQuery q(m_db);
        q.prepare(QLatin1String(sql));
        q.addBindValue(scope);
        q.addBindValue(room);
        run(q);
    }
    QSqlQuery(m_db).exec("PRAGMA wal_checkpoint(TRUNCATE)");
    removeImportedCopy();
}

void ChatHistoryManager::clearAll() {
    QSqlQuery q(m_db);
    q.exec("DELETE FROM messages");
    q.exec("DELETE FROM rooms");
    q.exec("PRAGMA wal_checkpoint(TRUNCATE)");
    removeImportedCopy();
}

QString ChatHistoryManager::privateDisplayName(const QString &clientId) const {
    QSqlQuery q(m_db);
    q.prepare("SELECT display FROM rooms WHERE scope='private' AND room=?");
    q.addBindValue(clientId);
    return run(q) && q.next() && !q.value(0).toString().isEmpty() ? q.value(0).toString() : clientId;
}

QList<SearchResult> ChatHistoryManager::searchAll(const QString &queryIn, int limit) const {
    const QString query = queryIn.trimmed().toLower();
    QList<SearchResult> res;
    if (query.isEmpty()) return res;
    QSqlQuery q(m_db);
    q.prepare("SELECT m.scope, m.room, COALESCE(r.display, m.room), m.entry FROM messages m "
              "LEFT JOIN rooms r ON r.scope=m.scope AND r.room=m.room "
              "WHERE instr(m.needle, ?) > 0 ORDER BY m.ts DESC, m.seq DESC LIMIT ?");
    q.addBindValue(query);
    q.addBindValue(limit);
    if (run(q))
        while (q.next())
            res.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), fromText(q.value(3).toString())});
    return res;
}

} // namespace bc
