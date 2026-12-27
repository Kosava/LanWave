#include "ServerClientNetwork.h"
#include "SystemInfo.h"
#include "../config/Constants.h"

#include <QDateTime>

namespace bc {

static double nowSecs() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }

ServerClientNetwork::ServerClientNetwork(UserManager *um, const QString &cid, const QString &nick,
                                         const QString &host, int port, QObject *parent)
    : INetwork(parent), m_um(um), m_host(host), m_port(port) {
    clientId = cid;
    nickname = nick;
    m_sock = new QTcpSocket(this);
    m_sock->setReadBufferSize(MAX_MESSAGE_LINE_BYTES + 1);
    connect(m_sock, &QTcpSocket::readyRead, this, &ServerClientNetwork::onReadyRead);
    connect(m_sock, &QTcpSocket::disconnected, this, &ServerClientNetwork::onDisconnected);
    connect(m_sock, &QTcpSocket::connected, this, &ServerClientNetwork::onConnected);
    connect(m_sock, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (!m_running) return;
        emit networkError(QStringLiteral("Greška konekcije ka serveru: %1").arg(m_sock->errorString()));
    });
    m_reconnect = new QTimer(this);
    m_reconnect->setSingleShot(true);
    connect(m_sock, &QAbstractSocket::stateChanged, this, [this](QAbstractSocket::SocketState state) {
        if (state != QAbstractSocket::UnconnectedState || !m_running) return;
        m_reconnect->start(m_retryMs);
        m_retryMs = qMin(30000, m_retryMs * 2);
    });
    connect(m_reconnect, &QTimer::timeout, this, &ServerClientNetwork::tryConnect);
    m_session = newUuid();
    m_um->setTimeoutsEnabled(false);
    m_heartbeatTimeoutMs = HEARTBEAT_TIMEOUT_MS;
    m_heartbeat = new QTimer(this);
    m_heartbeat->setInterval(HEARTBEAT_INTERVAL_MS);
    connect(m_heartbeat, &QTimer::timeout, this, [this] {
        if (m_lastReceived.elapsed() > m_heartbeatTimeoutMs) {
            emit networkError(QStringLiteral("Server ne odgovara. Povezujem se ponovo…"));
            m_sock->abort();
            return;
        }
        send({{"type", MSG_HEARTBEAT}});
    });
}

void ServerClientNetwork::start() {
    if (m_running) return;
    m_running = true;
    m_retryMs = 1000;
    tryConnect();
}

void ServerClientNetwork::stop() {
    m_running = false;
    m_reconnect->stop();
    if (m_sock->state() == QAbstractSocket::ConnectedState) {
        send({{"type", MSG_BYE}, {"id", clientId}});
        m_sock->disconnectFromHost();
    } else {
        m_sock->abort();
    }
}

void ServerClientNetwork::tryConnect() {
    if (m_running && m_sock->state() == QAbstractSocket::UnconnectedState)
        m_sock->connectToHost(m_host, quint16(m_port));
}

QJsonObject ServerClientNetwork::helloPayload() const {
    QJsonObject o{
        {"type", MSG_HELLO}, {"id", clientId}, {"session", m_session}, {"nickname", nickname},
        {"hostname", sysinfo::hostName()}, {"status", status}, {"os", sysinfo::osInfo()},
        {"avatar", avatarB64}, {"focus_active", windowActive},
        {"logon_name", sysinfo::logonName()}, {"cpu", sysinfo::cpuInfo()},
    };
    const int ram = sysinfo::ramMb();
    o.insert("ram_mb", ram >= 0 ? QJsonValue(ram) : QJsonValue(QJsonValue::Null));
    return o;
}

void ServerClientNetwork::onConnected() {
    m_retryMs = 1000;
    m_reconnect->stop();
    m_lastReceived.start();
    m_heartbeat->start();
    send(helloPayload());
    retryPending();
    emit connectionStateChanged(true);
}

void ServerClientNetwork::onDisconnected() {
    m_heartbeat->stop();
    m_buffer.clear();
    m_online.clear();
    m_fileRelayPort = 0;
    requeueAll();
    emit connectionStateChanged(false);
    for (const Peer &p : m_um->allPeers()) m_um->markOffline(p.clientId);
}

bool ServerClientNetwork::send(const QJsonObject &o) {
    if (m_sock->state() != QAbstractSocket::ConnectedState) return false;
    m_sock->write(toLine(o));
    return true;
}

void ServerClientNetwork::onReadyRead() {
    m_lastReceived.start();
    m_buffer += m_sock->readAll();
    QJsonObject msg;
    MessageRead result;
    while ((result = takeMessage(m_buffer, &msg)) == MessageRead::Ready) {
        handle(msg);
    }
    if (result == MessageRead::Oversized) {
        emit networkError(QStringLiteral("Server je poslao preveliku poruku - konekcija prekinuta."));
        m_sock->abort();
    }
}

void ServerClientNetwork::handle(const QJsonObject &msg) {
    const QString type = msg.value("type").toString();
    const QString sid = msg.value("id").toString();

    auto upsert = [&](const QJsonObject &info, const QString &id) {
        m_online.insert(id);
        const QString avatar = info.value("avatar").toString();
        std::optional<QString> av;
        if (!avatar.isEmpty()) av = avatar;
        const QJsonValue ramV = info.value("ram_mb");
        m_um->upsertPeer(id, info.value("nickname").toString(id.isEmpty() ? "?" : id), m_host, m_port,
                         info.value("hostname").toString(), info.value("status").toString("online"), av,
                         info.value("os").toString(), info.value("focus_active").toBool(true),
                         info.value("logon_name").toString(), info.value("cpu").toString(),
                         ramV.isDouble() ? ramV.toInt(-1) : -1);
    };

    if (type == MSG_ROSTER) {
        m_online.clear();
        const int rp = msg.value("file_relay_port").toInt(0);
        m_fileRelayPort = rp > 0 && rp <= 65535 ? rp : 0;
        for (const QJsonValue &v : msg.value("peers").toArray()) {
            const QJsonObject info = v.toObject();
            const QString id = info.value("id").toString();
            if (!id.isEmpty() && id != clientId) {
                QJsonObject i2 = info;
                if (!i2.contains("nickname")) i2.insert("nickname", "?");
                upsert(i2, id);
            }
        }
        retryPending();
        return;
    }

    if (type == MSG_ACK) {   // server je primio poruku za kanal
        acknowledge(QString(), msg.value("message_id").toString());
        return;
    }
    if (type == MSG_ERROR) {
        emit networkError(QStringLiteral("Server: %1").arg(msg.value("text").toString()));
        return;
    }

    if (sid.isEmpty() || sid == clientId) return;

    const QString channel = msg.value("channel").toString();
    const QString mid = msg.value("message_id").toString();

    if (type == MSG_HELLO) {
        upsert(msg, sid);
        retryPending();
    } else if (type == MSG_BYE) {
        m_online.remove(sid);
        m_um->markOffline(sid);
    } else if (type == MSG_STATUS_UPDATE) {
        if (const Peer *p = m_um->getPeer(sid)) m_um->setStatus(sid, msg.value("status").toString(p->status));
    } else if (type == MSG_CHAT) {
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
        send({{"type", MSG_PONG}, {"id", clientId}, {"target_id", sid}, {"t", msg.value("t")}});
    } else if (type == MSG_PONG) {
        const QJsonValue t = msg.value("t");
        if (t.isDouble()) {
            const int lat = int((nowSecs() - t.toDouble()) * 1000);
            m_um->setLatency(sid, lat);
            emit pongReceived(sid, lat);
        }
    } else if (type == MSG_BUZZ) {
        emit buzzReceived(sid);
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
bool ServerClientNetwork::writeText(const QString &recipient, const QByteArray &line) {
    if (!isConnected() || (!recipient.isEmpty() && !m_online.contains(recipient))) return false;
    return m_sock->write(line) == line.size();
}

QString ServerClientNetwork::sendChatMessage(const QString &channel, const QString &text, const QString &messageId) {
    const QString mid = messageId.isEmpty() ? newMessageId() : messageId;
    if (!submitText({QString()}, {{"type", MSG_CHAT}, {"id", clientId}, {"channel", channel}, {"text", text}, {"message_id", mid}})) return {};
    return mid;
}
QString ServerClientNetwork::sendPrivateMessage(const QString &t, const QString &text, const QString &messageId) {
    const QString mid = messageId.isEmpty() ? newMessageId() : messageId;
    if (!submitText({t}, {{"type", MSG_PRIVATE}, {"id", clientId}, {"target_id", t}, {"text", text}, {"message_id", mid}})) return {};
    return mid;
}
void ServerClientNetwork::sendChannelReaction(const QString &ch, const QString &mid, const QString &e) {
    send({{"type", MSG_REACTION}, {"id", clientId}, {"channel", ch}, {"message_id", mid}, {"emoji", e}});
}
void ServerClientNetwork::sendPrivateReaction(const QString &t, const QString &mid, const QString &e) {
    send({{"type", MSG_REACTION}, {"id", clientId}, {"target_id", t}, {"message_id", mid}, {"emoji", e}});
}
void ServerClientNetwork::sendChannelPin(const QString &ch, const QString &mid, bool p) {
    send({{"type", MSG_PIN}, {"id", clientId}, {"channel", ch}, {"message_id", mid}, {"pinned", p}});
}
void ServerClientNetwork::sendPrivatePin(const QString &t, const QString &mid, bool p) {
    send({{"type", MSG_PIN}, {"id", clientId}, {"target_id", t}, {"message_id", mid}, {"pinned", p}});
}
void ServerClientNetwork::sendChannelEdit(const QString &ch, const QString &mid, const QString &text) {
    changePending(mid, text);
    send({{"type", MSG_EDIT}, {"id", clientId}, {"channel", ch}, {"message_id", mid}, {"text", text}});
}
void ServerClientNetwork::sendPrivateEdit(const QString &t, const QString &mid, const QString &text) {
    changePending(mid, text);
    send({{"type", MSG_EDIT}, {"id", clientId}, {"target_id", t}, {"message_id", mid}, {"text", text}});
}
void ServerClientNetwork::sendChannelDelete(const QString &ch, const QString &mid) {
    removePending(mid);
    send({{"type", MSG_DELETE}, {"id", clientId}, {"channel", ch}, {"message_id", mid}});
}
void ServerClientNetwork::sendPrivateDelete(const QString &t, const QString &mid) {
    removePending(mid);
    send({{"type", MSG_DELETE}, {"id", clientId}, {"target_id", t}, {"message_id", mid}});
}
void ServerClientNetwork::sendChannelTyping(const QString &ch) {
    send({{"type", MSG_TYPING}, {"id", clientId}, {"channel", ch}});
}
void ServerClientNetwork::sendPrivateTyping(const QString &t) {
    send({{"type", MSG_TYPING}, {"id", clientId}, {"target_id", t}});
}
void ServerClientNetwork::sendReceipt(const QString &target, const QString &channel, const QString &mid, bool read) {
    if (target.isEmpty() || mid.isEmpty()) return;
    send({{"type", MSG_RECEIPT}, {"id", clientId}, {"target_id", target},
          {"channel", channel}, {"message_id", mid}, {"read", read}});
}

void ServerClientNetwork::sendPing(const QString &t) {
    send({{"type", MSG_PING}, {"id", clientId}, {"target_id", t}, {"t", nowSecs()}});
}
void ServerClientNetwork::sendBuzz(const QString &t) {
    send({{"type", MSG_BUZZ}, {"id", clientId}, {"target_id", t}});
}
void ServerClientNetwork::sendFileOffer(const QString &t, const QJsonObject &info) {
    send({{"type", MSG_FILE_OFFER}, {"id", clientId}, {"target_id", t}, {"file_info", info}});
}
void ServerClientNetwork::respondFileOffer(const QString &t, const QString &tid, bool accepted, int filePort) {
    QJsonObject o{{"type", accepted ? MSG_FILE_ACCEPT : MSG_FILE_REJECT}, {"id", clientId},
                  {"target_id", t}, {"transfer_id", tid}};
    if (accepted && filePort >= 0) o.insert("file_port", filePort);
    send(o);
}
void ServerClientNetwork::postToBoard(const QJsonObject &post) {
    send({{"type", MSG_BOARD_POST}, {"id", clientId}, {"post", post}});
}
void ServerClientNetwork::broadcastStatus(const QString &s) {
    status = s;
    send({{"type", MSG_STATUS_UPDATE}, {"id", clientId}, {"status", s}});
}
void ServerClientNetwork::refresh() { send(helloPayload()); }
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
