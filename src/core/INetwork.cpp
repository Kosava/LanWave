#include "INetwork.h"
#include "../config/Constants.h"

#include <QJsonDocument>
#include <QUuid>
#include <QSet>
#include <utility>

namespace bc {

static constexpr qint64 OutboxByteLimit = 32LL * 1024 * 1024;
static constexpr int OutboxEntryLimit = 4096;

INetwork::INetwork(QObject *parent) : QObject(parent), m_ackTimeoutMs(ACK_TIMEOUT_MS) {
    m_clock.start();
    m_retry.setInterval(5000);
    connect(&m_retry, &QTimer::timeout, this, &INetwork::retryPending);
}

int INetwork::pendingCount() const {
    int n = 0;
    for (const auto &e : m_outbox) n += e.sentAt < 0;
    return n;
}

void INetwork::updatePending() {
    if (m_outbox.isEmpty()) m_retry.stop();
    else if (!m_retry.isActive()) m_retry.start();
    emit pendingChanged(pendingCount());
}

void INetwork::acknowledge(const QString &recipient, const QString &mid) {
    if (m_outbox.removeIf([&](const Pending &e) { return e.sentAt >= 0 && e.mid == mid && e.recipient == recipient; }))
        updatePending();
}

void INetwork::requeue(const QString &recipient) {
    bool changed = false;
    for (auto &e : m_outbox)
        if (e.recipient == recipient && e.sentAt >= 0) { e.sentAt = -1; changed = true; }
    if (changed) QTimer::singleShot(0, this, &INetwork::updatePending);
}

void INetwork::requeueAll() {
    for (auto &e : m_outbox) e.sentAt = -1;
    updatePending();
}

bool INetwork::submitText(const QStringList &recipients, const QJsonObject &message) {
    const QByteArray line = toLine(message);
    qint64 remaining = OutboxByteLimit;
    QSet<QString> waiting;
    for (const auto &entry : std::as_const(m_outbox)) {
        remaining -= entry.line.size();
        if (entry.sentAt < 0) waiting.insert(entry.recipient);
    }
    if (line.size() > MAX_MESSAGE_LINE_BYTES || recipients.size() + m_outbox.size() > OutboxEntryLimit ||
        recipients.size() * line.size() > remaining) {
        emit networkError(QStringLiteral("Poruka je prevelika ili je red za slanje pun."));
        return false;
    }
    const auto mid = message.value("message_id").toString();
    for (const auto &recipient : recipients) {
        const bool sent = !waiting.contains(recipient) && writeText(recipient, line);
        m_outbox.append({recipient, mid, line, sent ? m_clock.elapsed() : -1, 0});   // čuva se do potvrde prijema
    }
    updatePending();
    return true;
}

void INetwork::retryPending() {
    if (m_outbox.isEmpty()) return;
    QSet<QString> waiting;
    const int before = pendingCount();
    for (qsizetype i = 0; i < m_outbox.size();) {
        const Pending e = m_outbox.at(i);
        const bool late = e.sentAt >= 0 && m_clock.elapsed() - e.sentAt >= m_ackTimeoutMs;
        if (late && e.attempts + 1 >= ACK_MAX_ATTEMPTS) {   // primalac ne potvrđuje (npr. ignoriše nas)
            m_outbox.removeAt(i);
            continue;
        }
        if (e.sentAt < 0 || late) {
            const bool sent = !waiting.contains(e.recipient) && writeText(e.recipient, e.line);
            if (!sent) waiting.insert(e.recipient);
            m_outbox[i].sentAt = sent ? m_clock.elapsed() : -1;
            m_outbox[i].attempts += late;
        }
        ++i;
    }
    if (pendingCount() != before || m_outbox.isEmpty()) updatePending();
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
