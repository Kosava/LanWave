#include "PeerNetwork.h"
#include "CallMedia.h"
#include "SystemInfo.h"
#include "../config/Constants.h"

#include <QDateTime>
#include <QSet>
#include <QSslConfiguration>

namespace bc {

static double nowSecs() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }

PeerNetwork::PeerNetwork(UserManager *um, const Identity &me, const QString &nick, QObject *parent)
    : INetwork(parent), m_um(um), m_me(me), m_heartbeatTimeoutMs(HEARTBEAT_TIMEOUT_MS) {
    clientId = me.id();
    nickname = nick;
    m_um->setTimeoutsEnabled(false);   // prisutnost određuje stanje veze
    m_heartbeat.setInterval(HEARTBEAT_INTERVAL_MS);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] {
        beat();
        const auto links = m_links.values();
        for (Link *l : links) {
            if (!l->ready) continue;
            if (l->lastReceived.elapsed() > m_heartbeatTimeoutMs) dropLink(l->sock);
            else writeLink(l, toLine({{"type", MSG_HEARTBEAT}}));
        }
    });
}

PeerNetwork::~PeerNetwork() {
    for (Link *l : std::as_const(m_links)) {
        l->sock->disconnect(this);
        delete l->sock;
        delete l;
    }
}

// ---------------------------------------------------------------- veze
PeerNetwork::Link *PeerNetwork::addLink(QSslSocket *s, const QString &peerId) {
    auto *l = new Link;
    l->sock = s;
    l->peerId = peerId;
    m_links.insert(s, l);
    s->setParent(this);
    s->setReadBufferSize(MAX_MESSAGE_LINE_BYTES + 1);
    connect(s, &QSslSocket::readyRead, this, [this, s] { readLink(s); });
    connect(s, &QSslSocket::disconnected, this, [this, s] { dropLink(s); });
    connect(s, &QSslSocket::errorOccurred, this, [this, s] { QTimer::singleShot(0, s, [this, s] { dropLink(s); }); });
    if (s->isEncrypted()) {
        QTimer::singleShot(0, s, [this, s] { linkEncrypted(s); });
    } else {
        connect(s, &QSslSocket::encrypted, this, [this, s] { linkEncrypted(s); });
        QTimer::singleShot(2 * HANDSHAKE_TIMEOUT_MS, s, [this, s] {
            const Link *link = m_links.value(s);
            if (link && !link->ready) dropLink(s);
        });
    }
    return l;
}

void PeerNetwork::linkEncrypted(QSslSocket *s) {
    Link *l = m_links.value(s);
    if (!l || l->ready) return;
    const QString id = deviceId(s->peerCertificate());
    if (id.isEmpty() || id == clientId || (!l->peerId.isEmpty() && id != l->peerId)
        || s->sslConfiguration().nextNegotiatedProtocol() != PROTO_CHAT) {
        dropLink(s);
        return;
    }
    l->peerId = id;
    l->ready = true;
    l->lastReceived.start();
    if (!m_heartbeat.isActive()) m_heartbeat.start();
    linkUp(l);
    if (!m_links.contains(s)) return;
    if (!l->pending.isEmpty()) s->write(l->pending);
    l->pending.clear();
    QTimer::singleShot(0, this, &PeerNetwork::retryPending);
    readLink(s);
}

// Posle prekida mreže stara, mrtva veza može još da postoji uz novu: važi ona sa koje je poslednje nešto stiglo.
PeerNetwork::Link *PeerNetwork::linkTo(const QString &peerId) const {
    Link *found = nullptr;
    for (Link *l : m_links) {
        if (l->peerId != peerId) continue;
        if (!found || (l->ready && (!found->ready || l->lastReceived.elapsed() < found->lastReceived.elapsed()))) found = l;
    }
    return found;
}

void PeerNetwork::dropLink(QSslSocket *s) {
    Link *l = m_links.take(s);
    if (!l) return;
    s->disconnect(this);
    s->abort();
    s->deleteLater();
    const QString id = l->peerId;
    const bool wasReady = l->ready;
    delete l;
    if (!wasReady) return;
    requeue(id);
    const Link *other = linkTo(id);
    if (!other || !other->ready) linkDown(id);
}

bool PeerNetwork::writeLink(Link *l, const QByteArray &line) {
    if (l->ready) return l->sock->write(line) == line.size();
    if (l->pending.size() + line.size() > MAX_MESSAGE_LINE_BYTES) return false;
    l->pending += line;   // čeka da se veza uspostavi
    return true;
}

void PeerNetwork::readLink(QSslSocket *s) {
    Link *l = m_links.value(s);
    if (!l || !l->ready) return;
    l->lastReceived.start();
    l->buffer += s->readAll();
    QJsonObject msg;
    MessageRead result;
    while ((result = takeMessage(l->buffer, &msg)) == MessageRead::Ready) {
        const QString type = msg.value("type").toString();
        if (type == MSG_BYE) { dropLink(s); return; }
        if (type != MSG_HEARTBEAT) linkMessage(l, msg);
        if (!m_links.contains(s)) return;
    }
    if (result == MessageRead::Oversized) {
        emit networkError(QStringLiteral("Korisnik je poslao preveliku poruku. Veza je prekinuta."));
        dropLink(s);
    }
}

// ---------------------------------------------------------------- predstavljanje
QJsonObject PeerNetwork::helloPayload() const {
    QJsonObject o{{"type", MSG_HELLO}, {"nickname", nickname}, {"status", status}, {"focus_active", windowActive},
                  {"device", "desktop"}, {"caps", CallMedia::available() ? QJsonArray{"voice", "files", "calls"} : QJsonArray{"voice", "files"}}};
    if (shareSystemInfo) {
        o.insert("hostname", sysinfo::hostName());
        o.insert("os", sysinfo::osInfo());
        o.insert("logon_name", sysinfo::logonName());
        o.insert("cpu", sysinfo::cpuInfo());
        if (const int ram = sysinfo::ramMb(); ram >= 0) o.insert("ram_mb", ram);
    }
    return o;
}

void PeerNetwork::acceptHello(const QString &id, const QJsonObject &info, const QString &ip, int port) {
    const auto text = [&](const char *key) { return info.value(QLatin1String(key)).toString().left(128); };
    const QString nick = info.value("nickname").toString().simplified().left(64);
    std::optional<QString> avatar;
    if (const QString a = info.value("avatar").toString(); !a.isEmpty() && a.size() <= MAX_AVATAR_CHARS) avatar = a;
    m_um->upsertPeer(id, nick.isEmpty() ? id.left(8) : nick, ip, port, text("hostname"),
                     info.value("status").toString(STATUS_ONLINE).left(16), avatar, text("os"),
                     info.value("focus_active").toBool(true), text("logon_name"), text("cpu"),
                     info.value("ram_mb").toInt(-1));
    if (Peer *p = m_um->getPeer(id)) {
        p->phone = info.value("device").toString() == QLatin1String("phone");
        const QJsonArray caps = info.value("caps").toArray();
        p->canCall = caps.contains("calls");
        p->canReceiveFiles = !info.contains("caps") || caps.contains("files");
    }
}

// ---------------------------------------------------------------- prijem
void PeerNetwork::dispatch(const QString &sid, const QJsonObject &msg, Scope scope) {
    if (sid.isEmpty() || sid == clientId) return;
    const QString type = msg.value("type").toString();
    const QString channel = msg.value("channel").toString();
    const QString mid = msg.value("message_id").toString();
    const bool forChannel = !channel.isEmpty();

    // Server sme da prenosi samo ono što pripada kanalu, a tunel samo privatno.
    static const QSet<QString> board{MSG_BOARD_POST, MSG_BOARD_SYNC};
    static const QSet<QString> both{MSG_REACTION, MSG_PIN, MSG_EDIT, MSG_DELETE, MSG_TYPING, MSG_RECEIPT};
    const bool channelMessage = type == MSG_CHAT || board.contains(type) || (both.contains(type) && forChannel);
    if ((scope == Scope::Channel && !channelMessage) || (scope == Scope::Private && channelMessage)) return;

    if (type == MSG_CHAT) {
        emit chatMessageReceived(forChannel ? channel : MAIN_CHANNEL, sid, msg.value("text").toString(), mid);
    } else if (type == MSG_PRIVATE) {
        emit privateMessageReceived(sid, msg.value("text").toString(), mid);
    } else if (type == MSG_RECEIPT) {
        if (mid.isEmpty() || !msg.value("read").isBool()) return;
        acknowledge(sid, mid);
        emit receiptReceived(sid, channel, mid, msg.value("read").toBool());
    } else if (type == MSG_PING) {
        toPeer(sid, {{"type", MSG_PONG}, {"t", msg.value("t")}});
    } else if (type == MSG_PONG) {
        const QJsonValue t = msg.value("t");
        if (!t.isDouble()) return;
        const int lat = int((nowSecs() - t.toDouble()) * 1000);
        m_um->setLatency(sid, lat);
        emit pongReceived(sid, lat);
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
        emit fileResponseReceived(sid, msg.value("transfer_id").toString(), type == MSG_FILE_ACCEPT);
    } else if (type == MSG_CALL_OFFER || type == MSG_CALL_RINGING || type == MSG_CALL_ANSWER || type == MSG_CALL_END) {
        emit callMessageReceived(sid, msg);
    } else if (type == MSG_BOARD_POST) {
        emit boardPostReceived(msg.value("post").toObject());
    } else if (type == MSG_BOARD_SYNC) {
        emit boardSyncReceived(msg.value("posts").toArray());
    }
}

// ---------------------------------------------------------------- slanje
QString PeerNetwork::sendChatMessage(const QString &channel, const QString &text, const QString &messageId) {
    const QString mid = messageId.isEmpty() ? newMessageId() : messageId;
    const QStringList to = channelRecipients();
    if (to.isEmpty()) emit networkError(QStringLiteral("Nema dostupnih korisnika. Poruka je samo lokalna."));
    return submitText(to, {{"type", MSG_CHAT}, {"channel", channel}, {"text", text}, {"message_id", mid}}) ? mid : QString();
}
QString PeerNetwork::sendPrivateMessage(const QString &t, const QString &text, const QString &messageId) {
    const QString mid = messageId.isEmpty() ? newMessageId() : messageId;
    return submitText({t}, {{"type", MSG_PRIVATE}, {"text", text}, {"message_id", mid}}) ? mid : QString();
}
void PeerNetwork::sendChannelReaction(const QString &ch, const QString &mid, const QString &emoji) {
    toChannel({{"type", MSG_REACTION}, {"channel", ch}, {"message_id", mid}, {"emoji", emoji}});
}
void PeerNetwork::sendPrivateReaction(const QString &t, const QString &mid, const QString &emoji) {
    toPeer(t, {{"type", MSG_REACTION}, {"message_id", mid}, {"emoji", emoji}});
}
void PeerNetwork::sendChannelPin(const QString &ch, const QString &mid, bool pinned) {
    toChannel({{"type", MSG_PIN}, {"channel", ch}, {"message_id", mid}, {"pinned", pinned}});
}
void PeerNetwork::sendPrivatePin(const QString &t, const QString &mid, bool pinned) {
    toPeer(t, {{"type", MSG_PIN}, {"message_id", mid}, {"pinned", pinned}});
}
void PeerNetwork::sendChannelEdit(const QString &ch, const QString &mid, const QString &text) {
    changePending(mid, text);
    toChannel({{"type", MSG_EDIT}, {"channel", ch}, {"message_id", mid}, {"text", text}});
}
void PeerNetwork::sendPrivateEdit(const QString &t, const QString &mid, const QString &text) {
    changePending(mid, text);
    toPeer(t, {{"type", MSG_EDIT}, {"message_id", mid}, {"text", text}});
}
void PeerNetwork::sendChannelDelete(const QString &ch, const QString &mid) {
    removePending(mid);
    toChannel({{"type", MSG_DELETE}, {"channel", ch}, {"message_id", mid}});
}
void PeerNetwork::sendPrivateDelete(const QString &t, const QString &mid) {
    removePending(mid);
    toPeer(t, {{"type", MSG_DELETE}, {"message_id", mid}});
}
void PeerNetwork::sendChannelTyping(const QString &ch) { toChannel({{"type", MSG_TYPING}, {"channel", ch}}); }
void PeerNetwork::sendPrivateTyping(const QString &t) { toPeer(t, {{"type", MSG_TYPING}}); }
void PeerNetwork::sendReceipt(const QString &target, const QString &channel, const QString &mid, bool read) {
    if (target.isEmpty() || mid.isEmpty()) return;
    QJsonObject o{{"type", MSG_RECEIPT}, {"message_id", mid}, {"read", read}};
    if (channel.isEmpty()) { toPeer(target, o); return; }
    o.insert("channel", channel);
    channelReceipt(target, o);
}
void PeerNetwork::sendPing(const QString &t) { toPeer(t, {{"type", MSG_PING}, {"t", nowSecs()}}); }
void PeerNetwork::sendBuzz(const QString &t) { toPeer(t, {{"type", MSG_BUZZ}}); }
void PeerNetwork::sendFileOffer(const QString &t, const QJsonObject &info) {
    toPeer(t, {{"type", MSG_FILE_OFFER}, {"file_info", info}});
}
void PeerNetwork::respondFileOffer(const QString &t, const QString &tid, bool accepted) {
    toPeer(t, {{"type", accepted ? MSG_FILE_ACCEPT : MSG_FILE_REJECT}, {"transfer_id", tid}});
}
void PeerNetwork::postToBoard(const QJsonObject &post) { toChannel({{"type", MSG_BOARD_POST}, {"post", post}}); }

} // namespace bc
