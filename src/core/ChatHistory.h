// Trajno čuvanje istorije chata (kanali + privatni razgovori) u JSON fajl.
// Format identičan Python verziji.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace bc {

struct SearchResult {
    QString scope;        // "channel" | "private"
    QString roomKey;
    QString roomLabel;
    QJsonObject entry;
};

class ChatHistoryManager {
public:
    static constexpr int MAX_MESSAGES_PER_ROOM = 300;

    explicit ChatHistoryManager(const QString &storagePath);

    QJsonArray channelMessages(const QString &name) const;
    void appendChannelMessage(const QString &name, const QJsonObject &entry);
    void clearChannel(const QString &name);

    QJsonArray privateMessages(const QString &clientId) const;
    void appendPrivateMessage(const QString &clientId, const QString &displayName, const QJsonObject &entry);
    void clearPrivate(const QString &clientId);

    void clearAll();
    QList<SearchResult> searchAll(const QString &query, int limit = 300) const;

    QStringList channelNames() const { return m_channels.keys(); }
    QStringList privateIds() const { return m_private.keys(); }
    QString privateDisplayName(const QString &clientId) const;

private:
    void load();
    void save() const;

    QString m_path;
    QJsonObject m_channels;   // name -> array
    QJsonObject m_private;    // id -> {display_name, messages}
};

} // namespace bc
