#include "ChatServer.h"
#include "INetwork.h"
#include "../config/Constants.h"

#include <QDir>
#include <QPointer>
#include <QSet>
#include <QTimer>

namespace bc {

static constexpr qint64 RelayBuffer = 1024 * 1024;
static constexpr int MaxRelaySockets = 512;
static constexpr int MaxClients = 512;
static constexpr int MaxBoardPosts = 500;
static constexpr int MaxBoardText = 4000;
static constexpr qint64 RateWindowMs = 10000;

// Prosleđuje samo onoliko koliko druga strana stiže da primi; ostatak čeka kod pošiljaoca.
static void pump(QAbstractSocket *src, QAbstractSocket *dst) {
    if (!src->isOpen()) return;
    if (dst->state() != QAbstractSocket::ConnectedState) { src->readAll(); return; }
    while (src->bytesAvailable() > 0 && dst->bytesToWrite() < RelayBuffer) dst->write(src->read(65536));
}

// ===================================================================== TunnelRelay
TunnelRelay::TunnelRelay(QObject *parent) : QObject(parent) {
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &TunnelRelay::onNewConnection);
}

int TunnelRelay::start(int portHint) {
    if (!m_server->listen(QHostAddress::AnyIPv4, quint16(portHint)))
        m_server->listen(QHostAddress::AnyIPv4, 0);
    return m_server->serverPort();
}

void TunnelRelay::stop() {
    m_server->close();
    m_preamble.clear();
    m_pending.clear();
    m_pendingId.clear();
    m_tickets.clear();
}

QString TunnelRelay::issueTicket() {
    const QString t = newMessageId() + newMessageId();
    m_tickets.insert(t, 2);
    QTimer::singleShot(60000, this, [this, t] { m_tickets.remove(t); });
    return t;
}

qint64 TunnelRelay::bufferedBytes() const {
    qint64 n = 0;
    for (const auto *s : findChildren<QTcpSocket *>()) n += s->bytesToWrite() + s->bytesAvailable();
    return n;
}

void TunnelRelay::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QTcpSocket *s = m_server->nextPendingConnection();
        s->setParent(this);
        s->setReadBufferSize(RelayBuffer);
        if (m_preamble.size() + m_pending.size() >= MaxRelaySockets) { s->abort(); s->deleteLater(); continue; }
        expire(s);
        m_preamble.insert(s, QByteArray());
        connect(s, &QTcpSocket::readyRead, this, [this, s] { onPreambleRead(s); });
        connect(s, &QTcpSocket::disconnected, this, [this, s] { onSideDisconnected(s); });
    }
}

void TunnelRelay::onPreambleRead(QTcpSocket *s) {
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
    parseJsonObject(line, &info);
    const QString tid = info.value("ticket").toString();
    const auto ticket = m_tickets.find(tid);
    if (ticket == m_tickets.end()) { s->abort(); return; }   // samo veze koje je server najavio
    if (--ticket.value() == 0) m_tickets.erase(ticket);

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
    if (partner.sock->state() != QAbstractSocket::ConnectedState) s->write(partner.sock->readAll());
    else pump(partner.sock, s);
    pump(s, partner.sock);
    // Pošiljalac je mogao da završi i zatvori vezu dok je čekao primaoca:
    // sve njegove bajtove smo upravo prosledili, pa zatvori i drugu stranu
    // (disconnectFromHost prvo isprazni bafer za pisanje).
    if (partner.sock->state() != QAbstractSocket::ConnectedState) {
        s->disconnectFromHost();
        partner.sock->deleteLater();
    }
}

void TunnelRelay::wirePair(QTcpSocket *a, QTcpSocket *b) {
    const auto direction = [](QTcpSocket *src, QTcpSocket *dst) {
        QPointer<QAbstractSocket> from(src), to(dst);   // „disconnected” stiže i iz destruktora
        connect(src, &QTcpSocket::readyRead, dst, [from, to] { if (from && to) pump(from, to); });
        connect(dst, &QTcpSocket::bytesWritten, src, [from, to] { if (from && to) pump(from, to); });
        connect(src, &QTcpSocket::disconnected, dst, [from, to] {
            if (!to || to->state() != QAbstractSocket::ConnectedState) return;
            if (from && from->isOpen()) to->write(from->readAll());   // najviše RelayBuffer
            to->disconnectFromHost();
        });
    };
    direction(a, b);
    direction(b, a);
}

void TunnelRelay::expire(QTcpSocket *s) {
    QPointer<QTcpSocket> guard(s);
    QTimer::singleShot(60000, this, [this, guard] {
        if (!guard) return;
        const QString tid = m_pendingId.value(guard);
        if (tid.isEmpty() && !m_preamble.contains(guard)) return;   // već spregnut
        m_preamble.remove(guard);
        m_pendingId.remove(guard);
        if (m_pending.value(tid).sock == guard) m_pending.remove(tid);
        guard->abort();
        guard->deleteLater();
    });
}

void TunnelRelay::onSideDisconnected(QTcpSocket *s) {
    m_preamble.remove(s);
    const QString tid = m_pendingId.value(s);
    if (!tid.isEmpty()) {
        auto it = m_pending.find(tid);
        if (it != m_pending.end() && it->sock == s) {
            if (s->bytesAvailable() > 0 || !it->leftover.isEmpty()) {
                // Pošiljalac je već završio slanje (npr. mali fajl) a primalac
                // još nije stigao: čuvaj primljene bajtove dok ne istekne expire().
                return;
            }
            m_pending.erase(it);
        }
        m_pendingId.remove(s);
    }
    s->deleteLater();
}

// ===================================================================== ChatServer
ChatServer::ChatServer(int port, const QString &dataDir, QObject *parent)
    : QObject(parent), m_port(port), m_me(Identity::load(dataDir + "/identity.pem")), m_access(dataDir + "/access.json") {
    m_server = new TlsServer(m_me, this);
    connect(m_server, &TlsServer::ready, this, [this](QSslSocket *s, const QString &id, const QByteArray &proto) {
        if (proto != PROTO_CHAT || m_clients.size() >= MaxClients) s->abort();
        else addClient(s, id);
    });
    m_relay = new TunnelRelay(this);
    m_clock.start();
    setTimeouts(HEARTBEAT_TIMEOUT_MS, LOGIN_TIMEOUT_MS, 5000);
    connect(&m_watchdog, &QTimer::timeout, this, &ChatServer::dropSilentClients);
}

QString ChatServer::defaultDataDir() { return QDir::homePath() + QStringLiteral("/.lanwave/server"); }

ServerAddress ChatServer::createInvite(const QString &host) {
    ServerAddress a;
    a.host = host;
    a.port = m_port;
    a.serverId = m_me.id();
    a.secret = m_access.createInvite();
    return a;
}

int ChatServer::clientCount() const { return int(m_clients.size()); }

bool ChatServer::start() {
    if (!m_me.isValid()) {
        emit logMessage(QStringLiteral("Greška: ključ servera nije dostupan."));
        return false;
    }
    const bool ok = m_server->listen(QHostAddress::Any, quint16(m_port));
    if (ok) {
        m_watchdog.start();
        m_relayPort = m_relay->start(TCP_FILE_RELAY_PORT);
        emit logMessage(QStringLiteral("Server sluša na portu %1 (tunel za privatne poruke i fajlove: %2)")
                            .arg(m_port).arg(m_relayPort));
    } else {
        emit logMessage(QStringLiteral("Greška: ne mogu da otvorim port %1: %2").arg(m_port).arg(m_server->errorString()));
    }
    return ok;
}

void ChatServer::stop() {
    m_watchdog.stop();
    const auto clients = m_clients;   // diskonekcija menja m_clients
    for (Handle *h : clients) h->sock->disconnectFromHost();
    m_server->close();
    m_relay->stop();
}

void ChatServer::addClient(QSslSocket *s, const QString &id) {
    auto *h = new Handle;
    h->sock = s;
    h->clientId = id;
    h->lastReceived.start();
    m_clients.append(h);
    s->setReadBufferSize(MAX_MESSAGE_LINE_BYTES + 1);
    connect(s, &QSslSocket::readyRead, this, [this, h] { onReadyRead(h); });
    connect(s, &QSslSocket::disconnected, this, [this, h] { onDisconnected(h); });
    QTimer::singleShot(0, s, [this, h] { if (m_clients.contains(h)) onReadyRead(h); });
}

ChatServer::Handle *ChatServer::find(const QString &id) const {
    for (Handle *h : m_clients)
        if (h->loggedIn && h->clientId == id) return h;
    return nullptr;
}

void ChatServer::onReadyRead(Handle *h) {
    const QByteArray data = h->sock->readAll();
    if (h->closing) return;
    if (h->loggedIn && !data.isEmpty()) h->lastReceived.start();   // pre prijave važi ukupan rok
    h->buffer += data;
    QJsonObject msg;
    MessageRead result;
    while ((result = takeMessage(h->buffer, &msg)) == MessageRead::Ready) {
        if (m_clock.elapsed() - h->windowStart >= RateWindowMs) { h->windowStart = m_clock.elapsed(); h->inWindow = 0; }
        if (++h->inWindow > m_maxPerWindow) { reject(h, QStringLiteral("Previše poruka za kratko vreme.")); return; }
        handleMessage(h, msg);
        if (!m_clients.contains(h) || h->closing) return;
    }
    if (result == MessageRead::Oversized) {
        emit logMessage(QStringLiteral("Klijent %1 je poslao preveliku poruku - diskonektovan.").arg(h->clientId));
        h->sock->abort();
    }
}

void ChatServer::setTimeouts(int silentMs, int loginMs, int checkEveryMs) {
    m_silentMs = silentMs;
    m_loginMs = loginMs;
    m_watchdog.setInterval(checkEveryMs);
}

void ChatServer::dropSilentClients() {
    QSet<QString> allowed;
    bool known = false;
    for (const auto &d : m_access.devices(&known)) allowed.insert(d.first);
    const auto clients = m_clients;   // abort() menja m_clients
    for (Handle *h : clients) {
        if (h->lastReceived.elapsed() > (h->loggedIn ? m_silentMs : m_loginMs)) h->sock->abort();
        else if (known && h->loggedIn && !h->closing && !allowed.contains(h->clientId))
            reject(h, QStringLiteral("Administrator je uklonio ovaj uređaj."));
    }
}

void ChatServer::reject(Handle *h, const QString &reason) {
    emit logMessage(QStringLiteral("Veza odbijena: %1").arg(reason));
    h->closing = true;
    sendTo(h, {{"type", MSG_ERROR}, {"text", reason}});
    h->sock->disconnectFromHost();
}

void ChatServer::handleHello(Handle *h, const QJsonObject &msg) {
    const QString nickname = msg.value("nickname").toString("?").simplified().left(64);
    const bool first = !h->loggedIn;
    if (first) {
        if (!m_access.allows(h->clientId) && !m_access.admit(h->clientId, msg.value("invite").toString(), nickname)) {
            reject(h, QStringLiteral("Potrebna je važeća pozivnica."));
            return;
        }
        // Isti ključ, nova veza: stara je zaostala.
        if (Handle *old = find(h->clientId)) old->sock->abort();
        h->loggedIn = true;
        h->lastReceived.start();
    }
    h->info = QJsonObject{{"id", h->clientId}, {"nickname", nickname}};
    for (const char *key : {"status", "avatar", "focus_active", "device", "hostname", "os", "logon_name", "cpu", "ram_mb"}) {
        const QJsonValue v = msg.value(QLatin1String(key));
        if (!v.isUndefined() && v.toString().size() <= (qstrcmp(key, "avatar") ? 128 : MAX_AVATAR_CHARS))
            h->info.insert(QLatin1String(key), v);
    }
    QJsonArray caps;   // šta klijent ume: "voice", "files", "calls"
    for (const QJsonValue &v : msg.value("caps").toArray())
        if (caps.size() < 16 && v.isString() && v.toString().size() <= 32) caps.append(v);
    if (!caps.isEmpty()) h->info.insert("caps", caps);
    if (first) {
        emit clientConnected(h->clientId);
        emit logMessage(QStringLiteral("Konekcija: %1 (%2)").arg(nickname, h->clientId));
        QJsonArray peers;
        for (Handle *c : std::as_const(m_clients))
            if (c->loggedIn && c != h) peers.append(c->info);
        sendTo(h, {{"type", MSG_ROSTER}, {"peers", peers}, {"relay_port", m_relayPort}});
        if (!m_boardPosts.isEmpty()) sendTo(h, {{"type", MSG_BOARD_SYNC}, {"posts", m_boardPosts}});
    }
    QJsonObject hello = h->info;
    hello.insert("type", MSG_HELLO);
    broadcast(hello, h);
}

void ChatServer::openTunnel(Handle *h, const QJsonObject &msg) {
    const QJsonValue request = msg.value("request");
    Handle *peer = find(msg.value("target_id").toString());
    if (!peer || peer == h) {
        sendTo(h, {{"type", MSG_TUNNEL}, {"request", request}});
        return;
    }
    const QString ticket = m_relay->issueTicket();
    sendTo(peer, {{"type", MSG_TUNNEL}, {"peer", h->clientId}, {"ticket", ticket}});
    sendTo(h, {{"type", MSG_TUNNEL}, {"request", request}, {"ticket", ticket}});
}

void ChatServer::handleMessage(Handle *h, QJsonObject msg) {
    const QString type = msg.value("type").toString();
    if (type == MSG_HELLO) { handleHello(h, msg); return; }
    if (!h->loggedIn) return;   // bez prijave nema ni slanja

    if (type == MSG_HEARTBEAT) { sendTo(h, {{"type", MSG_HEARTBEAT}}); return; }
    if (type == MSG_BYE) { h->closing = true; h->sock->disconnectFromHost(); return; }
    if (type == MSG_TUNNEL) { openTunnel(h, msg); return; }

    msg.insert("id", h->clientId);   // pošiljaoca određuje ključ, ne poruka

    if (type == MSG_BOARD_POST) {
        QJsonObject post = msg.value("post").toObject();
        post = {{"author", post.value("author").toString().left(64)}, {"text", post.value("text").toString().left(MaxBoardText)},
                {"timestamp", post.value("timestamp").toString().left(40)}};
        msg.insert("post", post);
        m_boardPosts.append(post);
        while (m_boardPosts.size() > MaxBoardPosts) m_boardPosts.removeFirst();
        broadcast(msg, h);
        return;
    }
    if (type == MSG_STATUS_UPDATE) {
        const QString status = msg.value("status").toString(STATUS_ONLINE).left(16);
        h->info.insert("status", status);
        broadcast({{"type", type}, {"id", h->clientId}, {"status", status}}, h);
        return;
    }

    // Preko servera ide samo ono što pripada kanalu; privatno ide kroz tunel.
    static const QSet<QString> channelTypes{MSG_CHAT, MSG_REACTION, MSG_PIN, MSG_EDIT, MSG_DELETE, MSG_RECEIPT, MSG_TYPING};
    if (!channelTypes.contains(type) || msg.value("channel").toString().isEmpty()) return;
    if (type == MSG_RECEIPT) {
        if (Handle *target = find(msg.value("target_id").toString())) sendTo(target, msg);
        return;
    }
    broadcast(msg, h);
    if (type == MSG_CHAT) sendTo(h, {{"type", MSG_ACK}, {"message_id", msg.value("message_id")}});
}

void ChatServer::broadcast(const QJsonObject &msg, Handle *exclude) {
    const QByteArray line = toLine(msg);
    for (Handle *c : std::as_const(m_clients))
        if (c != exclude && c->loggedIn) c->sock->write(line);
}

void ChatServer::sendTo(Handle *h, const QJsonObject &msg) { h->sock->write(toLine(msg)); }

void ChatServer::onDisconnected(Handle *h) {
    if (!m_clients.removeOne(h)) return;
    if (h->loggedIn) {
        broadcast({{"type", MSG_BYE}, {"id", h->clientId}}, h);
        emit clientDisconnected(h->clientId);
        emit logMessage(QStringLiteral("Diskonekcija: %1").arg(h->info.value("nickname").toString(h->clientId)));
    }
    h->sock->deleteLater();
    delete h;
}

} // namespace bc
