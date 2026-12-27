#include "INetwork.h"
#include "../config/Constants.h"

#include <QJsonDocument>
#include <QUuid>
#include <QSet>
#include <utility>

namespace bc {

static constexpr qint64 OutboxByteLimit = 32LL * 1024 * 1024;
static constexpr int OutboxEntryLimit = 4096;

INetwork::INetwork(QObject *parent) : QObject(parent) {
    m_retry.setInterval(5000);
    connect(&m_retry, &QTimer::timeout, this, &INetwork::retryPending);
}

void INetwork::updatePending() {
    if (m_outbox.isEmpty()) m_retry.stop();
    else if (!m_retry.isActive()) m_retry.start();
    emit pendingChanged(pendingCount());
}

bool INetwork::submitText(const QStringList &recipients, const QJsonObject &message) {
    const QByteArray line = toLine(message);
    qint64 remaining = OutboxByteLimit;
    QSet<QString> waiting;
    for (const auto &entry : std::as_const(m_outbox)) {
        remaining -= entry.line.size();
        waiting.insert(entry.recipient);
    }
    if (line.size() > MAX_MESSAGE_LINE_BYTES || recipients.size() + pendingCount() > OutboxEntryLimit ||
        recipients.size() * line.size() > remaining) {
        emit networkError(QStringLiteral("Poruka je prevelika ili je red za slanje pun."));
        return false;
    }
    const auto mid = message.value("message_id").toString();
    for (const auto &recipient : recipients) {
        if (waiting.contains(recipient) || !writeText(recipient, line))
            m_outbox.append({recipient, mid, line});
    }
    updatePending();
    return true;
}

void INetwork::retryPending() {
    if (m_outbox.isEmpty()) return;
    QSet<QString> waiting;
    const int before = pendingCount();
    m_outbox.removeIf([&](const Pending &entry) {
        if (waiting.contains(entry.recipient)) return false;
        if (writeText(entry.recipient, entry.line)) return true;
        waiting.insert(entry.recipient);
        return false;
    });
    if (pendingCount() != before) updatePending();
}

void INetwork::discardPendingFor(const QString &recipient) {
    if (m_outbox.removeIf([&](const Pending &e) { return e.recipient == recipient; })) updatePending();
}

void INetwork::removePending(const QString &mid) {
    if (m_outbox.removeIf([&](const Pending &e) { return e.mid == mid; })) updatePending();
}

void INetwork::changePending(const QString &mid, const QString &text) {
    QByteArray updated;
    qint64 bytes = 0;
    for (const auto &entry : std::as_const(m_outbox)) {
        if (entry.mid == mid && updated.isEmpty()) {
            auto obj = QJsonDocument::fromJson(entry.line).object();
            obj["text"] = text;
            updated = toLine(obj);
        }
        bytes += entry.mid == mid ? updated.size() : entry.line.size();
    }
    if (updated.size() > MAX_MESSAGE_LINE_BYTES || bytes > OutboxByteLimit) {
        removePending(mid);
        emit networkError(QStringLiteral("Izmenjena poruka je prevelika. Slanje je otkazano."));
        return;
    }
    for (auto &entry : m_outbox)
        if (entry.mid == mid) entry.line = updated;
}

QByteArray toLine(const QJsonObject &o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

bool parseJsonObject(const QByteArray &raw, QJsonObject *out) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return false;
    *out = doc.object();
    return true;
}

MessageRead takeMessage(QByteArray &buffer, QJsonObject *out) {
    while (true) {
        const qsizetype nl = buffer.indexOf('\n');
        if ((nl < 0 ? buffer.size() : nl) > MAX_MESSAGE_LINE_BYTES)
            return MessageRead::Oversized;
        if (nl < 0) return MessageRead::Incomplete;
        const QByteArray line = buffer.left(nl);
        buffer.remove(0, nl + 1);
        if (parseJsonObject(line, out)) return MessageRead::Ready;
    }
}

QString newMessageId() { return QUuid::createUuid().toString(QUuid::Id128); }
QString newUuid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

} // namespace bc
