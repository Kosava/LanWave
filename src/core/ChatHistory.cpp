#include "ChatHistory.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <algorithm>

namespace bc {

ChatHistoryManager::ChatHistoryManager(const QString &storagePath) : m_path(storagePath) { load(); }

void ChatHistoryManager::load() {
    QFile f(m_path);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) return;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return;
    const QJsonObject o = doc.object();
    m_channels = o.value(QStringLiteral("channels")).toObject();
    m_private = o.value(QStringLiteral("private")).toObject();
}

void ChatHistoryManager::save() const {
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QFile f(m_path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    QJsonObject root;
    root.insert(QStringLiteral("channels"), m_channels);
    root.insert(QStringLiteral("private"), m_private);
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

static QJsonArray trimmed(QJsonArray a) {
    while (a.size() > ChatHistoryManager::MAX_MESSAGES_PER_ROOM) a.removeFirst();
    return a;
}

QJsonArray ChatHistoryManager::channelMessages(const QString &name) const {
    return m_channels.value(name).toArray();
}

void ChatHistoryManager::appendChannelMessage(const QString &name, const QJsonObject &entry) {
    QJsonArray a = m_channels.value(name).toArray();
    a.append(entry);
    m_channels.insert(name, trimmed(a));
    save();
}

void ChatHistoryManager::clearChannel(const QString &name) {
    if (m_channels.contains(name)) { m_channels.remove(name); save(); }
}

QJsonArray ChatHistoryManager::privateMessages(const QString &clientId) const {
    return m_private.value(clientId).toObject().value(QStringLiteral("messages")).toArray();
}

void ChatHistoryManager::appendPrivateMessage(const QString &clientId, const QString &displayName,
                                              const QJsonObject &entry) {
    QJsonObject room = m_private.value(clientId).toObject();
    QJsonArray msgs = room.value(QStringLiteral("messages")).toArray();
    msgs.append(entry);
    room.insert(QStringLiteral("display_name"), displayName);
    room.insert(QStringLiteral("messages"), trimmed(msgs));
    m_private.insert(clientId, room);
    save();
}

void ChatHistoryManager::clearPrivate(const QString &clientId) {
    if (m_private.contains(clientId)) { m_private.remove(clientId); save(); }
}

void ChatHistoryManager::clearAll() {
    m_channels = QJsonObject();
    m_private = QJsonObject();
    save();
}

QString ChatHistoryManager::privateDisplayName(const QString &clientId) const {
    return m_private.value(clientId).toObject().value(QStringLiteral("display_name")).toString(clientId);
}

QList<SearchResult> ChatHistoryManager::searchAll(const QString &queryIn, int limit) const {
    const QString query = queryIn.trimmed().toLower();
    QList<SearchResult> res;
    if (query.isEmpty()) return res;
    auto matches = [&](const QJsonObject &e) {
        return e.value(QStringLiteral("text")).toString().toLower().contains(query) ||
               e.value(QStringLiteral("author")).toString().toLower().contains(query);
    };
    for (auto it = m_channels.begin(); it != m_channels.end(); ++it) {
        for (const QJsonValue &v : it.value().toArray()) {
            const QJsonObject e = v.toObject();
            if (matches(e)) res.append({QStringLiteral("channel"), it.key(), it.key(), e});
        }
    }
    for (auto it = m_private.begin(); it != m_private.end(); ++it) {
        const QJsonObject room = it.value().toObject();
        const QString label = room.value(QStringLiteral("display_name")).toString(it.key());
        for (const QJsonValue &v : room.value(QStringLiteral("messages")).toArray()) {
            const QJsonObject e = v.toObject();
            if (matches(e)) res.append({QStringLiteral("private"), it.key(), label, e});
        }
    }
    std::stable_sort(res.begin(), res.end(), [](const SearchResult &a, const SearchResult &b) {
        return a.entry.value(QStringLiteral("timestamp")).toString() >
               b.entry.value(QStringLiteral("timestamp")).toString();
    });
    if (res.size() > limit) res = res.mid(0, limit);
    return res;
}

} // namespace bc
