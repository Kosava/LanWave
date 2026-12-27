// Trajna istorija razgovora u SQLite bazi. Poruke se vraćaju kao JSON objekti:
// author, text, is_self, kind, timestamp, mid, sender, path, edited, deleted, pinned, reactions.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>

namespace bc {

struct SearchResult {
    QString scope;        // "channel" | "private"
    QString roomKey;
    QString roomLabel;
    QJsonObject entry;
};

class ChatHistoryManager {
public:
    static constexpr int DEFAULT_LOAD = 300;   // koliko se prikazuje pri otvaranju razgovora
    static constexpr int ALL = -1;

    // Ako baza ne postoji, uvozi se stara istorija iz istoimenog .json fajla.
    explicit ChatHistoryManager(const QString &databasePath);
    ~ChatHistoryManager();
    ChatHistoryManager(const ChatHistoryManager &) = delete;
    ChatHistoryManager &operator=(const ChatHistoryManager &) = delete;

    QJsonArray messages(const QString &scope, const QString &room, int limit = DEFAULT_LOAD) const;
    QJsonArray channelMessages(const QString &name, int limit = DEFAULT_LOAD) const { return messages("channel", name, limit); }
    QJsonArray privateMessages(const QString &id, int limit = DEFAULT_LOAD) const { return messages("private", id, limit); }

    // Vraća false ako poruka sa istim "mid" već postoji u razgovoru.
    bool append(const QString &scope, const QString &room, const QString &displayName, const QJsonObject &entry);
    bool appendChannelMessage(const QString &name, const QJsonObject &e) { return append("channel", name, name, e); }
    bool appendPrivateMessage(const QString &id, const QString &display, const QJsonObject &e) { return append("private", id, display, e); }

    bool contains(const QString &scope, const QString &room, const QString &mid) const;
    // Menja polja poruke; null vrednost briše polje. Ako je sender zadat, mora da bude autor poruke.
    bool patch(const QString &scope, const QString &room, const QString &mid, const QJsonObject &changes,
               const QString &sender = QString());

    void clearChannel(const QString &name) { clear("channel", name); }
    void clearPrivate(const QString &clientId) { clear("private", clientId); }
    void clearAll();

    QList<SearchResult> searchAll(const QString &query, int limit = 300) const;
    QString privateDisplayName(const QString &clientId) const;

private:
    bool open();
    void importJson();
    void clear(const QString &scope, const QString &room);
    void removeImportedCopy();

    QString m_path, m_connection;
    QSqlDatabase m_db;
};

} // namespace bc
