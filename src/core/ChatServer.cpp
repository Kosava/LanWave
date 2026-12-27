#include "ChatServer.h"
#include "INetwork.h"
#include "../config/Constants.h"

#include <QPointer>
#include <QTimer>

namespace bc {

// ===================================================================== FileRelay
FileRelay::FileRelay(QObject *parent) : QObject(parent) {
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &FileRelay::onNewConnection);
}

int FileRelay::start(int portHint) {
    if (!m_server->listen(QHostAddress::AnyIPv4, quint16(portHint)))
        m_server->listen(QHostAddress::AnyIPv4, 0);
    return m_server->serverPort();
}

void FileRelay::stop() {
    m_server->close();
    m_preamble.clear();
    m_pending.clear();
    m_pendingId.clear();
}

void FileRelay::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QTcpSocket *s = m_server->nextPendingConnection();
        s->setParent(this);
        m_preamble.insert(s, QByteArray());
        connect(s, &QTcpSocket::readyRead, this, [this, s] { onPreambleRead(s); });
        connect(s, &QTcpSocket::disconnected, this, [this, s] { onSideDisconnected(s); });
    }
}

void FileRelay::onPreambleRead(QTcpSocket *s) {
    auto it = m_preamble.find(s);
    if (it == m_preamble.end()) return;   // već spregnut
    QByteArray buf = it.value() + s->readAll();
    const int nl = buf.indexOf('\n');
    if (nl < 0) {
        if (buf.size() > 4096) {
            m_preamble.remove(s);
            s->abort();
        } else {
            it.value() = buf;
        }
        return;
    }
    const QByteArray line = buf.left(nl);
    const QByteArray rest = buf.mid(nl + 1);
    m_preamble.remove(s);

    QJsonObject info;
    if (!parseJsonObject(line, &info)) { s->abort(); return; }
    const QString tid = info.value("transfer_id").toString();
    const QString role = info.value("role").toString();
    if (tid.isEmpty() || (role != "send" && role != "recv")) { s->abort(); return; }

    auto pit = m_pending.find(tid);
    if (pit == m_pending.end()) {
        m_pending.insert(tid, {s, rest});
        m_pendingId.insert(s, tid);
        return;
    }
    const Pending partner = pit.value();
    m_pending.erase(pit);
    m_pendingId.remove(partner.sock);

    wirePair(s, partner.sock);
    // Redosled je bitan: prvo ostaci koje smo već pročitali uz preambule,
    // tek onda ono što je u međuvremenu ostalo neprocitano u OS baferima.
    if (!partner.leftover.isEmpty()) s->write(partner.leftover);
    if (!rest.isEmpty()) partner.sock->write(rest);
    if (partner.sock->bytesAvailable()) s->write(partner.sock->readAll());
    if (s->bytesAvailable()) partner.sock->write(s->readAll());
    // Pošiljalac je mogao da završi i zatvori vezu dok je čekao primaoca:
    // sve njegove bajtove smo upravo prosledili, pa zatvori i drugu stranu
    // (disconnectFromHost prvo isprazni bafer za pisanje).
    if (partner.sock->state() != QAbstractSocket::ConnectedState) {
        s->disconnectFromHost();
        partner.sock->deleteLater();
    }
}

void FileRelay::wirePair(QTcpSocket *a, QTcpSocket *b) {
    auto pump = [](QTcpSocket *src, QTcpSocket *dst) {
        if (dst->state() == QAbstractSocket::ConnectedState) dst->write(src->readAll());
        else src->readAll();
    };
    auto onDisc = [](QTcpSocket *other) {
        if (other->state() == QAbstractSocket::ConnectedState) other->disconnectFromHost();
    };
    QPointer<QTcpSocket> pa(a), pb(b);
    connect(a, &QTcpSocket::readyRead, a, [pa, pb, pump] { if (pa && pb) pump(pa, pb); });
    connect(b, &QTcpSocket::readyRead, b, [pa, pb, pump] { if (pa && pb) pump(pb, pa); });
    connect(a, &QTcpSocket::disconnected, a, [pb, onDisc] { if (pb) onDisc(pb); });
    connect(b, &QTcpSocket::disconnected, b, [pa, onDisc] { if (pa) onDisc(pa); });
}

void FileRelay::onSideDisconnected(QTcpSocket *s) {
    m_preamble.remove(s);
    const QString tid = m_pendingId.value(s);
    if (!tid.isEmpty()) {
        auto it = m_pending.find(tid);
        if (it != m_pending.end() && it->sock == s) {
            if (s->bytesAvailable() > 0 || !it->leftover.isEmpty()) {
                // Pošiljalac je već završio slanje (npr. mali fajl) a primalac
                // još nije stigao: ne bacaj već primljene bajtove - čuvaj
                // vezu u "pending" stanju do 60 s dok se druga strana ne pojavi.
                QPointer<QTcpSocket> guard(s);
                QTimer::singleShot(60000, this, [this, guard, tid] {
                    auto pit = m_pending.find(tid);
                    if (guard && pit != m_pending.end() && pit->sock == guard.data()) {
                        m_pending.erase(pit);
                        m_pendingId.remove(guard.data());
                        guard->deleteLater();
                    }
                });
                return;
            }
            m_pending.erase(it);
        }
        m_pendingId.remove(s);
    }
    s->deleteLater();
}

// ===================================================================== ChatServer
ChatServer::ChatServer(int port, QObject *parent) : QObject(parent), m_port(port) {
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &ChatServer::onNewConnection);
    m_relay = new FileRelay(this);
}

int ChatServer::clientCount() const { return int(m_clients.size()); }

bool ChatServer::start() {
    const bool ok = m_server->listen(QHostAddress::Any, quint16(m_port));
    if (ok) {
        m_fileRelayPort = m_relay->start(TCP_FILE_RELAY_PORT);
        emit logMessage(QStringLiteral("Server sluša na portu %1 (relej za fajlove/slike/glas: %2)")
                            .arg(m_port).arg(m_fileRelayPort));
    } else {
        emit logMessage(QStringLiteral("Greška: ne mogu da otvorim port %1: %2").arg(m_port).arg(m_server->errorString()));
    }
    return ok;
}

void ChatServer::stop() {
    for (Handle *h : std::as_const(m_clients)) h->sock->disconnectFromHost();
    m_server->close();
    m_relay->stop();
}

void ChatServer::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QTcpSocket *s = m_server->nextPendingConnection();
        s->setParent(this);
        auto *h = new Handle;
        h->sock = s;
        m_clients.append(h);
        s->setReadBufferSize(MAX_MESSAGE_LINE_BYTES + 1);
        connect(s, &QTcpSocket::readyRead, this, [this, h] { onReadyRead(h); });
        connect(s, &QTcpSocket::disconnected, this, [this, h] { onDisconnected(h); });
    }
}

void ChatServer::onReadyRead(Handle *h) {
    h->buffer += h->sock->readAll();
    QJsonObject msg;
    MessageRead result;
    while ((result = takeMessage(h->buffer, &msg)) == MessageRead::Ready) {
        handleMessage(h, msg);
        if (!m_clients.contains(h)) return;
    }
    if (result == MessageRead::Oversized) {
        emit logMessage(QStringLiteral("Klijent %1 je poslao preveliku poruku - diskonektovan.")
                            .arg(h->clientId.isEmpty() ? "?" : h->clientId));
        h->sock->abort();
    }
}

void ChatServer::handleMessage(Handle *h, const QJsonObject &msg) {
    const QString type = msg.value("type").toString();

    if (type == MSG_HELLO) {
        h->clientId = msg.value("id").toString();
        h->info = QJsonObject{
            {"id", msg.value("id")},
            {"nickname", msg.value("nickname").toString("?")},
            {"hostname", msg.value("hostname").toString()},
            {"status", msg.value("status").toString("online")},
            {"os", msg.value("os").toString()},
            {"avatar", msg.value("avatar").toString()},
            {"focus_active", msg.value("focus_active").toBool(true)},
            {"logon_name", msg.value("logon_name").toString()},
            {"cpu", msg.value("cpu").toString()},
            {"ram_mb", msg.value("ram_mb")},
        };
        emit clientConnected(h->clientId);
        emit logMessage(QStringLiteral("Konekcija: %1 (%2)").arg(h->info.value("nickname").toString(), h->clientId));
        QJsonArray peers;
        for (Handle *c : std::as_const(m_clients))
            if (!c->clientId.isEmpty()) peers.append(c->info);
        sendTo(h, {{"type", MSG_ROSTER}, {"peers", peers}, {"file_relay_port", m_fileRelayPort}});
        if (!m_boardPosts.isEmpty())
            sendTo(h, {{"type", MSG_BOARD_SYNC}, {"id", "server"}, {"posts", m_boardPosts}});
        relay(msg, h);
        return;
    }

    if (type == MSG_BOARD_POST) m_boardPosts.append(msg.value("post").toObject());

    if (type == MSG_STATUS_UPDATE && !h->clientId.isEmpty())
        h->info.insert("status", msg.value("status").toString(h->info.value("status").toString()));

    const QString target = msg.value("target_id").toString();
    if (!target.isEmpty()) {
        for (Handle *c : std::as_const(m_clients)) {
            if (c->clientId == target) { sendTo(c, msg); break; }
        }
        return;
    }
    relay(msg, h);
}

void ChatServer::relay(const QJsonObject &msg, Handle *exclude) {
    for (Handle *c : std::as_const(m_clients))
        if (c != exclude) sendTo(c, msg);
}

void ChatServer::sendTo(Handle *h, const QJsonObject &msg) { h->sock->write(toLine(msg)); }

void ChatServer::onDisconnected(Handle *h) {
    if (!m_clients.contains(h)) return;
    m_clients.removeAll(h);
    if (!h->clientId.isEmpty()) {
        emit clientDisconnected(h->clientId);
        emit logMessage(QStringLiteral("Diskonekcija: %1").arg(h->info.value("nickname").toString(h->clientId)));
    }
    h->sock->deleteLater();
    delete h;
}

} // namespace bc
