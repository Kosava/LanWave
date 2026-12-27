#include "P2PNetwork.h"
#include "SystemInfo.h"
#include "../config/Constants.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkDatagram>

namespace bc {

static double nowSecs() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }

P2PNetwork::P2PNetwork(UserManager *um, const QString &cid, const QString &nick,
                       const QString &broadcastAddress, QObject *parent)
    : INetwork(parent), m_um(um) {
    clientId = cid;
    nickname = nick;
    m_broadcastTarget = broadcastAddress.isEmpty() ? QHostAddress(QHostAddress::Broadcast)
                                                   : QHostAddress(broadcastAddress);

    m_udp = new QUdpSocket(this);
    m_udp->bind(QHostAddress::AnyIPv4, UDP_DISCOVERY_PORT,
                QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
    connect(m_udp, &QUdpSocket::readyRead, this, &P2PNetwork::onUdpReadyRead);

    m_helloTimer = new QTimer(this);
    m_helloTimer->setInterval(DISCOVERY_BROADCAST_INTERVAL_MS);
    connect(m_helloTimer, &QTimer::timeout, this, &P2PNetwork::broadcastHello);

    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &P2PNetwork::onNewConnection);
    if (!m_server->listen(QHostAddress::AnyIPv4, TCP_MESSAGE_PORT))
        m_server->listen(QHostAddress::AnyIPv4, 0);
    m_listenPort = m_server->serverPort();

    connect(m_um, &UserManager::userJoined, this, &P2PNetwork::sendAvatarToNewPeer);
}

P2PNetwork::~P2PNetwork() {
    qDeleteAll(m_all);
    m_all.clear();
}

void P2PNetwork::sendAvatarToNewPeer(const QString &id) {
    if (!avatarB64.isEmpty())
        sendToPeer(id, {{"type", MSG_AVATAR}, {"id", clientId}, {"avatar", avatarB64}});
}

void P2PNetwork::setAvatar(const QString &b64) {
    avatarB64 = b64;
    broadcastToAll({{"type", MSG_AVATAR}, {"id", clientId}, {"avatar", b64}});
}

void P2PNetwork::start() {
    broadcastHello();
    m_helloTimer->start();
}

void P2PNetwork::stop() {
    m_helloTimer->stop();
    broadcastBye();
    m_udp->close();
    const auto connections = m_all;
    for (Conn *c : connections)
        if (c->sock) c->sock->disconnectFromHost();
    m_server->close();
}

// ---------------------------------------------------------------- UDP
void P2PNetwork::broadcastHello() {
    QJsonObject o{
        {"type", MSG_HELLO},
        {"id", clientId},
        {"nickname", nickname},
        {"hostname", sysinfo::hostName()},
        {"tcp_port", m_listenPort},
        {"status", status},
        {"os", sysinfo::osInfo()},
        {"focus_active", windowActive},
        {"logon_name", sysinfo::logonName()},
        {"cpu", sysinfo::cpuInfo()},
    };
    const int ram = sysinfo::ramMb();
    o.insert("ram_mb", ram >= 0 ? QJsonValue(ram) : QJsonValue(QJsonValue::Null));
    sendUdp(o);
}

void P2PNetwork::broadcastFocus(bool active) {
    windowActive = active;
    broadcastHello();
}

void P2PNetwork::broadcastBye() { sendUdp({{"type", MSG_BYE}, {"id", clientId}}); }

void P2PNetwork::broadcastStatus(const QString &s) {
    status = s;
    sendUdp({{"type", MSG_STATUS_UPDATE}, {"id", clientId}, {"status", s}});
}

void P2PNetwork::sendUdp(const QJsonObject &payload) {
    if (m_udp->state() != QAbstractSocket::BoundState) return;
    m_udp->writeDatagram(QJsonDocument(payload).toJson(QJsonDocument::Compact), m_broadcastTarget,
                         UDP_DISCOVERY_PORT);
}

void P2PNetwork::onUdpReadyRead() {
    while (m_udp->hasPendingDatagrams()) {
        const QNetworkDatagram dg = m_udp->receiveDatagram();
        if (!dg.isValid()) continue;
        QJsonObject msg;
        if (!parseJsonObject(dg.data(), &msg)) continue;
        QHostAddress a = dg.senderAddress();
        QString ip = a.toString();
        bool ok = false;
        const quint32 v4 = a.toIPv4Address(&ok);
        if (ok) ip = QHostAddress(v4).toString();
        handleUdp(msg, ip);
    }
}

void P2PNetwork::handleUdp(const QJsonObject &msg, const QString &senderIp) {
    const QString type = msg.value("type").toString();
    const QString sid = msg.value("id").toString();
    if (sid.isEmpty() || sid == clientId) return;

    if (type == MSG_HELLO) {
        const bool known = m_um->getPeer(sid) != nullptr;
        std::optional<bool> focus;
        if (msg.contains("focus_active")) focus = msg.value("focus_active").toBool(true);
        else focus = true;
        const QJsonValue ramV = msg.value("ram_mb");
        m_um->upsertPeer(sid, msg.value("nickname").toString(sid), senderIp,
                         msg.value("tcp_port").toInt(TCP_MESSAGE_PORT), msg.value("hostname").toString(),
                         msg.value("status").toString("online"), std::nullopt, msg.value("os").toString(), focus,
                         msg.value("logon_name").toString(), msg.value("cpu").toString(),
                         ramV.isDouble() ? ramV.toInt(-1) : -1);
        if (!known) broadcastHello();
    } else if (type == MSG_BYE) {
        m_um->markOffline(sid);
    } else if (type == MSG_STATUS_UPDATE) {
        if (const Peer *p = m_um->getPeer(sid))
            m_um->setStatus(sid, msg.value("status").toString(p->status));
    }
}

// ---------------------------------------------------------------- TCP
void P2PNetwork::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QTcpSocket *s = m_server->nextPendingConnection();
        auto *c = new Conn;
        c->sock = s;
        s->setParent(this);
        m_in.append(c);
        m_all.append(c);
        s->setReadBufferSize(MAX_MESSAGE_LINE_BYTES + 1);
        connect(s, &QTcpSocket::readyRead, this, [this, c] { onTcpReadyRead(c); });
        connect(s, &QTcpSocket::disconnected, this, [this, c] { dropConn(c); });
    }
}

void P2PNetwork::dropConn(Conn *c) {
    if (!m_all.contains(c)) return;
    if (!c->peerId.isEmpty()) requeue(c->peerId);
    m_in.removeAll(c);
    for (auto it = m_out.begin(); it != m_out.end();) {
        if (it.value() == c) it = m_out.erase(it);
        else ++it;
    }
    m_all.removeAll(c);
    if (c->sock) {
        c->sock->disconnect(this);
        c->sock->deleteLater();
    }
    delete c;
}

P2PNetwork::Conn *P2PNetwork::getOrCreateOutConn(const QString &id) {
    Conn *existing = m_out.value(id, nullptr);
    if (existing) {
        const auto st = existing->sock->state();
        // povezana ILI povezivanje u toku: koristi istu vezu (poruke se redaju u c->pending)
        if (st == QAbstractSocket::ConnectedState || st == QAbstractSocket::ConnectingState ||
            st == QAbstractSocket::HostLookupState)
            return existing;
    }
    const Peer *peer = m_um->getPeer(id);
    if (!peer) return nullptr;

    if (existing) dropConn(existing);

    auto *c = new Conn;
    c->sock = new QTcpSocket(this);
    c->peerId = id;
    m_out.insert(id, c);
    m_all.append(c);
    c->sock->setReadBufferSize(MAX_MESSAGE_LINE_BYTES + 1);
    connect(c->sock, &QTcpSocket::readyRead, this, [this, c] { onTcpReadyRead(c); });
    connect(c->sock, &QTcpSocket::disconnected, this, [this, c] { dropConn(c); });
    connect(c->sock, &QTcpSocket::connected, this, [this, c] {
        QTimer::singleShot(0, this, &P2PNetwork::retryPending);
        if (!c->pending.isEmpty()) {
            c->sock->write(c->pending);
            c->pending.clear();
        }
    });
    connect(c->sock, &QAbstractSocket::errorOccurred, this, [this, id, c](QAbstractSocket::SocketError) {
        c->pending.clear();   // Tekstualne poruke čekaju odvojeno u INetwork.
        const Conn *cc = m_out.value(id, nullptr);
        emit networkError(QStringLiteral("Konekcija ka %1 nije uspela: %2")
                              .arg(id, cc && cc->sock ? cc->sock->errorString() : QString()));
    });
    c->sock->connectToHost(peer->ip, quint16(peer->tcpPort));
    return c;
}

bool P2PNetwork::sendToPeer(const QString &id, const QJsonObject &payload) {
    Conn *c = getOrCreateOutConn(id);
    if (!c) return false;
    const QByteArray line = toLine(payload);
    if (c->sock->state() == QAbstractSocket::ConnectedState) {
        c->sock->write(line);
        return true;
    }
    // Povezivanje je asinhrono (UI se ne blokira): poruke čekaju u c->pending dok veza ne uspe.
    if (c->pending.size() + line.size() > MAX_MESSAGE_LINE_BYTES) return false;
    c->pending += line;
    return true;
}

void P2PNetwork::broadcastToAll(const QJsonObject &payload) {
    for (const Peer &p : m_um->allPeers()) sendToPeer(p.clientId, payload);
}

void P2PNetwork::onTcpReadyRead(Conn *c) {
    c->buffer += c->sock->readAll();
    QJsonObject msg;
    MessageRead result;
    while ((result = takeMessage(c->buffer, &msg)) == MessageRead::Ready) {
        handleTcp(msg, c);
        if (!m_all.contains(c)) return;
    }
    if (result == MessageRead::Oversized) {
        emit networkError(QStringLiteral("Peer je poslao preveliku poruku - konekcija prekinuta."));
        c->sock->abort();
    }
}

void P2PNetwork::handleTcp(const QJsonObject &msg, Conn *c) {
    const QString type = msg.value("type").toString();
    const QString sid = msg.value("id").toString();

    if (sid.isEmpty() || sid == clientId) return;
    if (c->peerId.isEmpty()) c->peerId = sid;
    else if (c->peerId != sid) return;   // jedna veza ne može da govori u ime više korisnika

    // Ulazna veza se koristi za odgovore samo ako stiže sa adrese na kojoj je taj korisnik otkriven.
    if (m_in.contains(c) && !m_out.contains(sid)) {
        const Peer *known = m_um->getPeer(sid);
        if (known && QHostAddress(known->ip).isEqual(c->sock->peerAddress(), QHostAddress::TolerantConversion))
            m_out.insert(sid, c);
    }

    const QString channel = msg.value("channel").toString();
    const QString mid = msg.value("message_id").toString();

    if (type == MSG_CHAT) {
        emit chatMessageReceived(msg.value("channel").toString(MAIN_CHANNEL), sid, msg.value("text").toString(), mid);
    } else if (type == MSG_RECEIPT) {
        if (!sid.isEmpty() && sid != clientId && !mid.isEmpty() && msg.value("target_id").toString() == clientId
            && msg.value("read").isBool()) {
            acknowledge(sid, mid);
            emit receiptReceived(sid, channel, mid, msg.value("read").toBool());
        }
    } else if (type == MSG_PRIVATE) {
        emit privateMessageReceived(sid, msg.value("text").toString(), mid);
    } else if (type == MSG_PING) {
        sendToPeer(sid, {{"type", MSG_PONG}, {"id", clientId}, {"t", msg.value("t")}});
    } else if (type == MSG_PONG) {
        const QJsonValue t = msg.value("t");
        if (t.isDouble()) {
            const int lat = int((nowSecs() - t.toDouble()) * 1000);
            m_um->setLatency(sid, lat);
            emit pongReceived(sid, lat);
        }
    } else if (type == MSG_BUZZ) {
        emit buzzReceived(sid);
    } else if (type == MSG_AVATAR) {
        m_um->setAvatar(sid, msg.value("avatar").toString());
    } else if (type == MSG_REACTION) {
        emit reactionReceived(sid, channel, mid, msg.value("emoji").toString());
    } else if (type == MSG_PIN) {
        emit pinReceived(sid, channel, mid, msg.value("pinned").toBool());
    } else if (type == MSG_EDIT) {
        emit editReceived(sid, channel, mid, msg.value("text").toString());
    } else if (type == MSG_DELETE) {
        emit deleteReceived(sid, channel, mid);
    } else if (type == MSG_TYPING) {
        emit typingReceived(sid, channel);
    } else if (type == MSG_FILE_OFFER) {
        emit fileOfferReceived(sid, msg.value("file_info").toObject());
    } else if (type == MSG_FILE_ACCEPT || type == MSG_FILE_REJECT) {
        emit fileResponseReceived(sid, msg.value("transfer_id").toString(), type == MSG_FILE_ACCEPT,
                                  msg.value("file_port").toInt(0));
    } else if (type == MSG_BOARD_POST) {
        emit boardPostReceived(msg.value("post").toObject());
    } else if (type == MSG_BOARD_SYNC) {
        emit boardSyncReceived(msg.value("posts").toArray());
    }
}

// ---------------------------------------------------------------- javni API
bool P2PNetwork::writeText(const QString &recipient, const QByteArray &line) {
    const auto *peer = m_um->getPeer(recipient);
    if (!peer || peer->status == STATUS_OFFLINE) return false;
    Conn *c = getOrCreateOutConn(recipient);
    return c && c->sock->state() == QAbstractSocket::ConnectedState && c->sock->write(line) == line.size();
}

QString P2PNetwork::sendChatMessage(const QString &channel, const QString &text, const QString &messageId) {
    const QString mid = messageId.isEmpty() ? newMessageId() : messageId;
    QStringList peers;
    for (const auto &peer : m_um->allPeers())
        if (peer.status != STATUS_OFFLINE) peers.append(peer.clientId);
    if (peers.isEmpty()) emit networkError(QStringLiteral("Nema dostupnih korisnika. Poruka je samo lokalna."));
    if (!submitText(peers, {{"type", MSG_CHAT}, {"id", clientId}, {"channel", channel}, {"text", text}, {"message_id", mid}})) return {};
    return mid;
}
QString P2PNetwork::sendPrivateMessage(const QString &t, const QString &text, const QString &messageId) {
    const QString mid = messageId.isEmpty() ? newMessageId() : messageId;
    if (!submitText({t}, {{"type", MSG_PRIVATE}, {"id", clientId}, {"text", text}, {"message_id", mid}})) return {};
    return mid;
}
void P2PNetwork::sendChannelReaction(const QString &ch, const QString &mid, const QString &emoji) {
    broadcastToAll({{"type", MSG_REACTION}, {"id", clientId}, {"channel", ch}, {"message_id", mid}, {"emoji", emoji}});
}
void P2PNetwork::sendPrivateReaction(const QString &t, const QString &mid, const QString &emoji) {
    sendToPeer(t, {{"type", MSG_REACTION}, {"id", clientId}, {"message_id", mid}, {"emoji", emoji}});
}
void P2PNetwork::sendChannelPin(const QString &ch, const QString &mid, bool pinned) {
    broadcastToAll({{"type", MSG_PIN}, {"id", clientId}, {"channel", ch}, {"message_id", mid}, {"pinned", pinned}});
}
void P2PNetwork::sendPrivatePin(const QString &t, const QString &mid, bool pinned) {
    sendToPeer(t, {{"type", MSG_PIN}, {"id", clientId}, {"message_id", mid}, {"pinned", pinned}});
}
void P2PNetwork::sendChannelEdit(const QString &ch, const QString &mid, const QString &text) {
    changePending(mid, text);
    broadcastToAll({{"type", MSG_EDIT}, {"id", clientId}, {"channel", ch}, {"message_id", mid}, {"text", text}});
}
void P2PNetwork::sendPrivateEdit(const QString &t, const QString &mid, const QString &text) {
    changePending(mid, text);
    sendToPeer(t, {{"type", MSG_EDIT}, {"id", clientId}, {"message_id", mid}, {"text", text}});
}
void P2PNetwork::sendChannelDelete(const QString &ch, const QString &mid) {
    removePending(mid);
    broadcastToAll({{"type", MSG_DELETE}, {"id", clientId}, {"channel", ch}, {"message_id", mid}});
}
void P2PNetwork::sendPrivateDelete(const QString &t, const QString &mid) {
    removePending(mid);
    sendToPeer(t, {{"type", MSG_DELETE}, {"id", clientId}, {"message_id", mid}});
}
void P2PNetwork::sendChannelTyping(const QString &ch) {
    broadcastToAll({{"type", MSG_TYPING}, {"id", clientId}, {"channel", ch}});
}
void P2PNetwork::sendPrivateTyping(const QString &t) {
    sendToPeer(t, {{"type", MSG_TYPING}, {"id", clientId}});
}
void P2PNetwork::sendReceipt(const QString &target, const QString &channel, const QString &mid, bool read) {
    if (target.isEmpty() || mid.isEmpty()) return;
    sendToPeer(target, {{"type", MSG_RECEIPT}, {"id", clientId}, {"target_id", target},
          {"channel", channel}, {"message_id", mid}, {"read", read}});
}

void P2PNetwork::sendPing(const QString &t) {
    sendToPeer(t, {{"type", MSG_PING}, {"id", clientId}, {"t", nowSecs()}});
}
void P2PNetwork::sendBuzz(const QString &t) { sendToPeer(t, {{"type", MSG_BUZZ}, {"id", clientId}}); }
void P2PNetwork::sendFileOffer(const QString &t, const QJsonObject &info) {
    sendToPeer(t, {{"type", MSG_FILE_OFFER}, {"id", clientId}, {"file_info", info}});
}
void P2PNetwork::respondFileOffer(const QString &t, const QString &tid, bool accepted, int filePort) {
    QJsonObject o{{"type", accepted ? MSG_FILE_ACCEPT : MSG_FILE_REJECT}, {"id", clientId}, {"transfer_id", tid}};
    if (accepted && filePort >= 0) o.insert("file_port", filePort);
    sendToPeer(t, o);
}
void P2PNetwork::postToBoard(const QJsonObject &post) {
    broadcastToAll({{"type", MSG_BOARD_POST}, {"id", clientId}, {"post", post}});
}
void P2PNetwork::syncBoardTo(const QString &t, const QJsonArray &posts) {
    sendToPeer(t, {{"type", MSG_BOARD_SYNC}, {"id", clientId}, {"posts", posts}});
}
void P2PNetwork::setNickname(const QString &n) {
    nickname = n;
    broadcastHello();
}

} // namespace bc
