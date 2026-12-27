#include "ServerClientNetwork.h"
#include "../config/Constants.h"

namespace bc {

ServerClientNetwork::ServerClientNetwork(UserManager *um, const Identity &me, const QString &nick,
                                         const ServerAddress &server, QObject *parent)
    : PeerNetwork(um, me, nick, parent), m_address(server) {
    m_sock = new QSslSocket(this);
    useIdentity(m_sock, me, {PROTO_CHAT}, server.serverId);
    m_sock->setReadBufferSize(MAX_MESSAGE_LINE_BYTES + 1);
    connect(m_sock, &QSslSocket::readyRead, this, &ServerClientNetwork::onReadyRead);
    connect(m_sock, &QSslSocket::disconnected, this, &ServerClientNetwork::onDisconnected);
    connect(m_sock, &QSslSocket::encrypted, this, [this] {
        m_lastReceived.start();
        m_heartbeat.start();
        sendHello();
    });
    connect(m_sock, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError e) {
        if (!m_running) return;
        const QString id = deviceId(m_sock->peerCertificate());
        if (e == QAbstractSocket::SslHandshakeFailedError && !id.isEmpty() && id != m_address.serverId)
            emit networkError(QStringLiteral("Ključ servera ne odgovara pozivnici. Veza je odbijena."));
        else
            emit networkError(QStringLiteral("Greška konekcije ka serveru: %1").arg(m_sock->errorString()));
    });
    m_reconnect.setSingleShot(true);
    connect(m_sock, &QSslSocket::stateChanged, this, [this](QAbstractSocket::SocketState state) {
        if (state != QAbstractSocket::UnconnectedState || !m_running) return;
        m_reconnect.start(m_retryMs);
        m_retryMs = qMin(30000, m_retryMs * 2);
    });
    connect(&m_reconnect, &QTimer::timeout, this, &ServerClientNetwork::tryConnect);
}

ServerClientNetwork::~ServerClientNetwork() { m_sock->disconnect(this); }

void ServerClientNetwork::start() {
    if (m_running) return;
    if (!m_address.isValid()) {
        emit networkError(QStringLiteral("Za server je potrebna pozivnica. Unesi je u podešavanjima mreže."));
        return;
    }
    m_running = true;
    m_retryMs = 1000;
    tryConnect();
}

void ServerClientNetwork::stop() {
    m_running = false;
    m_reconnect.stop();
    const auto sockets = m_links.keys();
    for (QSslSocket *s : sockets) dropLink(s);
    if (m_sock->isEncrypted()) {
        send({{"type", MSG_BYE}});
        m_sock->disconnectFromHost();
    } else {
        m_sock->abort();
    }
}

void ServerClientNetwork::tryConnect() {
    if (m_running && m_sock->state() == QAbstractSocket::UnconnectedState)
        m_sock->connectToHostEncrypted(m_address.host, quint16(m_address.port));
}

void ServerClientNetwork::beat() {
    if (!m_sock->isEncrypted()) return;
    if (m_lastReceived.elapsed() > m_heartbeatTimeoutMs) {
        emit networkError(QStringLiteral("Server ne odgovara. Povezujem se ponovo…"));
        m_sock->abort();
        return;
    }
    send({{"type", MSG_HEARTBEAT}});
}

void ServerClientNetwork::sendHello() {
    QJsonObject o = helloPayload();
    o.insert("avatar", avatarB64);
    if (!m_loggedIn && !m_address.secret.isEmpty()) o.insert("invite", m_address.secret);
    send(o);
}

void ServerClientNetwork::onDisconnected() {
    m_buffer.clear();
    m_online.clear();
    m_requests.clear();
    m_relayPort = 0;
    const bool was = std::exchange(m_loggedIn, false);
    const auto sockets = m_links.keys();
    for (QSslSocket *s : sockets) dropLink(s);
    requeueAll();
    if (was) emit connectionStateChanged(false);
    for (const Peer &p : m_um->allPeers()) m_um->markOffline(p.clientId);
}

bool ServerClientNetwork::send(const QJsonObject &o) {
    if (!m_sock->isEncrypted()) return false;
    m_sock->write(toLine(o));
    return true;
}

void ServerClientNetwork::onReadyRead() {
    m_lastReceived.start();
    m_buffer += m_sock->readAll();
    QJsonObject msg;
    MessageRead result;
    while ((result = takeMessage(m_buffer, &msg)) == MessageRead::Ready) handle(msg);
    if (result == MessageRead::Oversized) {
        emit networkError(QStringLiteral("Server je poslao preveliku poruku - konekcija prekinuta."));
        m_sock->abort();
    }
}

void ServerClientNetwork::handle(const QJsonObject &msg) {
    const QString type = msg.value("type").toString();
    const QString sid = msg.value("id").toString();

    if (type == MSG_ROSTER) {
        m_online.clear();
        m_relayPort = qBound(0, msg.value("relay_port").toInt(), 65535);
        m_retryMs = 1000;
        const bool first = !std::exchange(m_loggedIn, true);
        for (const QJsonValue &v : msg.value("peers").toArray()) {
            const QString id = v.toObject().value("id").toString();
            if (!isDeviceId(id) || id == clientId) continue;
            m_online.insert(id);
            acceptHello(id, v.toObject(), m_address.host, m_address.port);
        }
        if (first) emit connectionStateChanged(true);
        retryPending();
    } else if (type == MSG_ACK) {   // server je primio poruku za kanal
        acknowledge(QString(), msg.value("message_id").toString());
    } else if (type == MSG_ERROR) {
        emit networkError(QStringLiteral("Server: %1").arg(msg.value("text").toString().left(200)));
    } else if (type == MSG_TUNNEL) {
        joinTunnel(msg);
    } else if (type == MSG_BOARD_SYNC) {
        emit boardSyncReceived(msg.value("posts").toArray());
    } else if (!isDeviceId(sid) || sid == clientId) {
        return;
    } else if (type == MSG_HELLO) {
        m_online.insert(sid);
        acceptHello(sid, msg, m_address.host, m_address.port);
        retryPending();
    } else if (type == MSG_BYE) {
        m_online.remove(sid);
        m_um->markOffline(sid);
        while (Link *l = linkTo(sid)) dropLink(l->sock);
    } else if (type == MSG_STATUS_UPDATE) {
        m_um->setStatus(sid, msg.value("status").toString(STATUS_ONLINE).left(16));
    } else if (m_online.contains(sid)) {
        dispatch(sid, msg, Scope::Channel);
    }
}

// ---------------------------------------------------------------- tunel
void ServerClientNetwork::requestTunnel(QSslSocket *s, const QString &peerId) {
    const QString request = newMessageId();
    m_requests.insert(request, s);
    connect(s, &QObject::destroyed, this, [this, request] { m_requests.remove(request); });
    send({{"type", MSG_TUNNEL}, {"target_id", peerId}, {"request", request}});
}

PeerNetwork::Link *ServerClientNetwork::openTunnel(const QString &peerId) {
    if (!m_loggedIn || !m_online.contains(peerId)) return nullptr;
    auto *s = new QSslSocket(this);
    useIdentity(s, m_me, {PROTO_CHAT}, peerId);
    Link *l = addLink(s, peerId);
    requestTunnel(s, peerId);
    return l;
}

QSslSocket *ServerClientNetwork::openFileStream(const QString &peerId) {
    if (!m_loggedIn || !m_online.contains(peerId)) return nullptr;
    auto *s = new QSslSocket(this);
    useIdentity(s, m_me, {PROTO_FILE}, peerId);
    requestTunnel(s, peerId);
    return s;
}

void ServerClientNetwork::enterRelay(QSslSocket *s, const QString &ticket, std::function<void()> connected) {
    connect(s, &QSslSocket::connected, s, [s, ticket, connected] {
        s->write(toLine({{"ticket", ticket}}));
        s->flush();
        connected();
    });
    s->connectToHost(m_address.host, quint16(m_relayPort));
}

void ServerClientNetwork::joinTunnel(const QJsonObject &msg) {
    const QString ticket = msg.value("ticket").toString();
    const QString request = msg.value("request").toString();
    if (!request.isEmpty()) {
        QSslSocket *s = m_requests.take(request);
        if (!s) return;
        if (!ticket.isEmpty()) enterRelay(s, ticket, [s] { s->startClientEncryption(); });
        else if (m_links.contains(s)) dropLink(s);   // korisnik više nije tu
        else s->deleteLater();
        return;
    }
    const QString peer = msg.value("peer").toString();
    if (ticket.isEmpty() || !m_online.contains(peer)) return;
    auto *s = new QSslSocket(this);
    QTimer::singleShot(HANDSHAKE_TIMEOUT_MS, s, [s] { if (!s->isEncrypted()) s->deleteLater(); });
    enterRelay(s, ticket, [this, s, peer] {
        acceptSecure(s, m_me, peer, [this, s](const QString &id, const QByteArray &proto) {
            if (proto == PROTO_FILE) emit fileStreamReceived(s, id);
            else addLink(s, id);
        });
    });
}

// ---------------------------------------------------------------- slanje
bool ServerClientNetwork::writeText(const QString &recipient, const QByteArray &line) {
    if (!m_loggedIn) return false;
    if (recipient.isEmpty()) return m_sock->write(line) == line.size();
    Link *l = linkTo(recipient);
    if (!l) openTunnel(recipient);
    return l && l->ready && writeLink(l, line);
}

bool ServerClientNetwork::toPeer(const QString &id, const QJsonObject &msg) {
    Link *l = linkTo(id);
    if (!l) l = openTunnel(id);
    return l && writeLink(l, toLine(msg));
}

bool ServerClientNetwork::channelReceipt(const QString &target, const QJsonObject &msg) {
    QJsonObject o = msg;
    o.insert("target_id", target);
    return toChannel(o);
}

void ServerClientNetwork::broadcastStatus(const QString &s) {
    status = s;
    toChannel({{"type", MSG_STATUS_UPDATE}, {"status", s}});
}
void ServerClientNetwork::refresh() { if (m_loggedIn) sendHello(); }
void ServerClientNetwork::broadcastFocus(bool active) {
    windowActive = active;
    refresh();
}
void ServerClientNetwork::setNickname(const QString &n) {
    nickname = n;
    refresh();
}
void ServerClientNetwork::setAvatar(const QString &b64) {
    avatarB64 = b64;
    refresh();
}

} // namespace bc
