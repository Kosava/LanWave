#include "P2PNetwork.h"
#include "../config/Constants.h"

#include <QJsonDocument>
#include <QNetworkDatagram>

namespace bc {

static constexpr int MaxAddresses = 1024;
static constexpr int MaxLinks = 512;

P2PNetwork::P2PNetwork(UserManager *um, const Identity &me, const QString &nick, const QString &broadcastAddress, QObject *parent,
                       int discoveryPort)
    : PeerNetwork(um, me, nick, parent), m_discoveryPort(discoveryPort) {
    m_broadcastTarget = broadcastAddress.isEmpty() ? QHostAddress(QHostAddress::Broadcast) : QHostAddress(broadcastAddress);
    m_udp = new QUdpSocket(this);
    m_udp->bind(QHostAddress::AnyIPv4, quint16(discoveryPort), QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
    connect(m_udp, &QUdpSocket::readyRead, this, &P2PNetwork::onUdpReadyRead);
    m_beacon.setInterval(DISCOVERY_BROADCAST_INTERVAL_MS);
    connect(&m_beacon, &QTimer::timeout, this, &P2PNetwork::sendBeacon);

    m_server = new TlsServer(me, this);
    connect(m_server, &TlsServer::ready, this, [this](QSslSocket *s, const QString &id, const QByteArray &proto) {
        if (id == clientId || m_links.size() >= MaxLinks) s->abort();
        else if (proto == PROTO_FILE) emit fileStreamReceived(s, id);
        else addLink(s, id);
    });
    if (!m_server->listen(QHostAddress::AnyIPv4, TCP_MESSAGE_PORT)) m_server->listen(QHostAddress::AnyIPv4, 0);
}

void P2PNetwork::start() {
    sendBeacon();
    m_beacon.start();
}

void P2PNetwork::stop() {
    m_beacon.stop();
    m_udp->close();
    m_server->close();
    const auto sockets = m_links.keys();
    for (QSslSocket *s : sockets) {
        if (Link *l = m_links.value(s); l && l->ready) {
            writeLink(l, toLine({{"type", MSG_BYE}}));
            s->flush();
        }
        s->disconnectFromHost();
    }
}

// ---------------------------------------------------------------- pronalaženje
void P2PNetwork::sendBeacon() {
    if (m_udp->state() != QAbstractSocket::BoundState || !m_me.isValid()) return;
    m_udp->writeDatagram(QJsonDocument(QJsonObject{{"lanwave", 2}, {"id", clientId}, {"port", listenPort()}})
                             .toJson(QJsonDocument::Compact), m_broadcastTarget, quint16(m_discoveryPort));
}

void P2PNetwork::onUdpReadyRead() {
    while (m_udp->hasPendingDatagrams()) {
        const QNetworkDatagram dg = m_udp->receiveDatagram(1024);
        QJsonObject msg;
        if (!dg.isValid() || !parseJsonObject(dg.data(), &msg)) continue;
        bool ok = false;
        const quint32 v4 = dg.senderAddress().toIPv4Address(&ok);
        handleBeacon(msg, ok ? QHostAddress(v4).toString() : dg.senderAddress().toString());
    }
}

// Paket nije dokaz ko je tu: samo kaže gde da pokušamo. Identitet se proverava u TLS vezi.
void P2PNetwork::handleBeacon(const QJsonObject &msg, const QString &ip) {
    const QString id = msg.value("id").toString();
    const int port = msg.value("port").toInt();
    if (msg.value("lanwave").toInt() != 2 || !isDeviceId(id) || id == clientId || port < 1 || port > 65535) return;
    if (!m_addresses.contains(id)) {
        if (m_addresses.size() >= MaxAddresses) m_addresses.erase(m_addresses.begin());
        QTimer::singleShot(0, this, &P2PNetwork::sendBeacon);   // da i novi uređaj odmah sazna za nas
    }
    Address &a = m_addresses[id];
    a.ip = ip;
    a.port = port;
    if (linkTo(id)) { a.unanswered = 0; return; }
    // Vezu otvara uređaj sa manjim ID-jem; drugi pokušava tek ako veza ne stigne (npr. zbog firewall-a).
    if (clientId < id || ++a.unanswered >= 3) connectToAddress(ip, port, id);
}

void P2PNetwork::connectToAddress(const QString &host, int port, const QString &expectedId) {
    if (m_links.size() >= MaxLinks || !m_me.isValid()) return;
    auto *s = new QSslSocket(this);
    useIdentity(s, m_me, {PROTO_CHAT}, expectedId);
    addLink(s, expectedId);
    s->connectToHostEncrypted(host, quint16(port));
}

QSslSocket *P2PNetwork::openFileStream(const QString &peerId) {
    const Peer *p = m_um->getPeer(peerId);
    if (!p || p->tcpPort <= 0) return nullptr;
    auto *s = new QSslSocket(this);
    useIdentity(s, m_me, {PROTO_FILE}, peerId);
    s->connectToHostEncrypted(p->ip, quint16(p->tcpPort));
    return s;
}

// ---------------------------------------------------------------- veze
void P2PNetwork::linkUp(Link *l) {
    QJsonObject hello = helloPayload();
    hello.insert("port", listenPort());
    writeLink(l, toLine(hello));
    if (!avatarB64.isEmpty()) writeLink(l, toLine({{"type", MSG_AVATAR}, {"avatar", avatarB64}}));
}

void P2PNetwork::linkDown(const QString &peerId) { m_um->markOffline(peerId); }

void P2PNetwork::linkMessage(Link *l, const QJsonObject &msg) {
    const QString type = msg.value("type").toString();
    const QString id = l->peerId;
    if (type == MSG_HELLO) {
        bool ok = false;
        const quint32 v4 = l->sock->peerAddress().toIPv4Address(&ok);
        acceptHello(id, msg, ok ? QHostAddress(v4).toString() : l->sock->peerAddress().toString(),
                    qBound(0, msg.value("port").toInt(), 65535));
        retryPending();
    } else if (!m_um->getPeer(id)) {
        return;   // prvo predstavljanje, pa poruke
    } else if (type == MSG_STATUS_UPDATE) {
        m_um->setStatus(id, msg.value("status").toString(STATUS_ONLINE).left(16));
    } else if (type == MSG_AVATAR) {
        const QString a = msg.value("avatar").toString();
        if (a.size() <= MAX_AVATAR_CHARS) m_um->setAvatar(id, a);
    } else {
        dispatch(id, msg, Scope::Any);
    }
}

// ---------------------------------------------------------------- slanje
QStringList P2PNetwork::channelRecipients() const {
    QStringList out;
    for (const Peer &p : m_um->allPeers())
        if (p.status != STATUS_OFFLINE) out.append(p.clientId);
    return out;
}

bool P2PNetwork::writeText(const QString &recipient, const QByteArray &line) {
    Link *l = linkTo(recipient);
    return l && l->ready && writeLink(l, line);
}

bool P2PNetwork::toPeer(const QString &id, const QJsonObject &msg) {
    Link *l = linkTo(id);
    return l && l->ready && writeLink(l, toLine(msg));
}

bool P2PNetwork::toChannel(const QJsonObject &msg) {
    QSet<QString> done;
    const QByteArray line = toLine(msg);
    const auto links = m_links.values();
    for (Link *l : links) {
        if (!l->ready || done.contains(l->peerId)) continue;
        done.insert(l->peerId);
        writeLink(linkTo(l->peerId), line);
    }
    return !done.isEmpty();
}

void P2PNetwork::syncBoardTo(const QString &t, const QJsonArray &posts) {
    if (!posts.isEmpty()) toPeer(t, {{"type", MSG_BOARD_SYNC}, {"posts", posts}});
}
void P2PNetwork::broadcastStatus(const QString &s) {
    status = s;
    toChannel({{"type", MSG_STATUS_UPDATE}, {"status", s}});
}
void P2PNetwork::broadcastFocus(bool active) {
    windowActive = active;
    setNickname(nickname);
}
void P2PNetwork::setNickname(const QString &n) {
    nickname = n;
    QJsonObject hello = helloPayload();
    hello.insert("port", listenPort());
    toChannel(hello);
}
void P2PNetwork::setAvatar(const QString &b64) {
    avatarB64 = b64;
    toChannel({{"type", MSG_AVATAR}, {"avatar", b64}});
}

} // namespace bc
