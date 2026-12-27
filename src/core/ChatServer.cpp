#include "ChatServer.h"
#include "INetwork.h"
#include "../config/Constants.h"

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

qint64 FileRelay::bufferedBytes() const {
    qint64 n = 0;
    for (const auto *s : findChildren<QTcpSocket *>()) n += s->bytesToWrite() + s->bytesAvailable();
    return n;
}

void FileRelay::onNewConnection() {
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

void FileRelay::wirePair(QTcpSocket *a, QTcpSocket *b) {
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

void FileRelay::expire(QTcpSocket *s) {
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

void FileRelay::onSideDisconnected(QTcpSocket *s) {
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
ChatServer::ChatServer(int port, QObject *parent) : QObject(parent), m_port(port) {
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &ChatServer::onNewConnection);
    m_relay = new FileRelay(this);
    m_clock.start();
    setTimeouts(HEARTBEAT_TIMEOUT_MS, LOGIN_TIMEOUT_MS, 5000);
    connect(&m_watchdog, &QTimer::timeout, this, &ChatServer::dropSilentClients);
}

int ChatServer::clientCount() const { return int(m_clients.size()); }

bool ChatServer::start() {
    const bool ok = m_server->listen(QHostAddress::Any, quint16(m_port));
    if (ok) {
        m_watchdog.start();
        m_fileRelayPort = m_relay->start(TCP_FILE_RELAY_PORT);
        emit logMessage(QStringLiteral("Server sluša na portu %1 (relej za fajlove/slike/glas: %2)")
                            .arg(m_port).arg(m_fileRelayPort));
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

void ChatServer::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QTcpSocket *s = m_server->nextPendingConnection();
        s->setParent(this);
        if (m_clients.size() >= MaxClients) { s->abort(); s->deleteLater(); continue; }
        auto *h = new Handle;
        h->sock = s;
        h->lastReceived.start();
        m_clients.append(h);
        s->setReadBufferSize(MAX_MESSAGE_LINE_BYTES + 1);
        connect(s, &QTcpSocket::readyRead, this, [this, h] { onReadyRead(h); });
        connect(s, &QTcpSocket::disconnected, this, [this, h] { onDisconnected(h); });
    }
}

void ChatServer::onReadyRead(Handle *h) {
    const QByteArray data = h->sock->readAll();
    if (h->closing) return;
    if (!h->clientId.isEmpty()) h->lastReceived.start();   // pre prijave važi ukupan rok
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
        emit logMessage(QStringLiteral("Klijent %1 je poslao preveliku poruku - diskonektovan.")
                            .arg(h->clientId.isEmpty() ? "?" : h->clientId));
        h->sock->abort();
    }
}

void ChatServer::setTimeouts(int silentMs, int loginMs, int checkEveryMs) {
    m_silentMs = silentMs;
    m_loginMs = loginMs;
    m_watchdog.setInterval(checkEveryMs);
}

void ChatServer::dropSilentClients() {
    const auto clients = m_clients;   // abort() menja m_clients
    for (Handle *h : clients)
        if (h->lastReceived.elapsed() > (h->clientId.isEmpty() ? m_loginMs : m_silentMs)) h->sock->abort();
}

void ChatServer::reject(Handle *h, const QString &reason) {
    emit logMessage(QStringLiteral("Veza odbijena: %1").arg(reason));
    h->closing = true;
    sendTo(h, {{"type", MSG_ERROR}, {"text", reason}});
    h->sock->disconnectFromHost();
}

void ChatServer::handleHello(Handle *h, const QJsonObject &msg) {
    const QString id = msg.value("id").toString();
    if (!h->clientId.isEmpty() && id != h->clientId) {
        reject(h, QStringLiteral("Promena identiteta nije dozvoljena."));
        return;
    }
    if (h->clientId.isEmpty()) {
        if (id.isEmpty() || id.size() > 64 || id == QLatin1String("server")) {
            reject(h, QStringLiteral("Neispravan ID korisnika."));
            return;
        }
        const QString session = msg.value("session").toString();
        const auto clients = m_clients;
        for (Handle *c : clients) {
            if (c == h || c->clientId != id) continue;
            // Isti klijent se vratio pre nego što je stara veza istekla.
            if (!session.isEmpty() && c->session == session) c->sock->abort();
            else { reject(h, QStringLiteral("Korisnik sa istim ID-jem je već povezan.")); return; }
        }
        h->session = session;
    }
    const bool first = h->clientId.isEmpty();
    h->clientId = id;
    h->info = QJsonObject{
        {"id", id},
        {"nickname", msg.value("nickname").toString("?").left(64)},
        {"hostname", msg.value("hostname").toString()},
        {"status", msg.value("status").toString("online")},
        {"os", msg.value("os").toString()},
        {"avatar", msg.value("avatar").toString()},
        {"focus_active", msg.value("focus_active").toBool(true)},
        {"logon_name", msg.value("logon_name").toString()},
        {"cpu", msg.value("cpu").toString()},
        {"ram_mb", msg.value("ram_mb")},
    };
    if (first) {
        emit clientConnected(id);
        emit logMessage(QStringLiteral("Konekcija: %1 (%2)").arg(h->info.value("nickname").toString(), id));
        QJsonArray peers;
        for (Handle *c : std::as_const(m_clients))
            if (!c->clientId.isEmpty()) peers.append(c->info);
        sendTo(h, {{"type", MSG_ROSTER}, {"peers", peers}, {"file_relay_port", m_fileRelayPort}});
        if (!m_boardPosts.isEmpty())
            sendTo(h, {{"type", MSG_BOARD_SYNC}, {"id", "server"}, {"posts", m_boardPosts}});
    }
    QJsonObject hello = h->info;
    hello.insert("type", MSG_HELLO);
    broadcast(hello, h);
}

void ChatServer::handleMessage(Handle *h, QJsonObject msg) {
    const QString type = msg.value("type").toString();
    if (type == MSG_HELLO) { handleHello(h, msg); return; }
    if (h->clientId.isEmpty()) return;   // bez prijave nema ni slanja

    if (type == MSG_HEARTBEAT) { sendTo(h, {{"type", MSG_HEARTBEAT}}); return; }
    if (type == MSG_BYE) { h->closing = true; h->sock->disconnectFromHost(); return; }

    // Samo ove poruke klijenti smeju da šalju jedni drugima.
    static const QSet<QString> relayed{
        MSG_CHAT, MSG_PRIVATE, MSG_PING, MSG_PONG, MSG_BUZZ, MSG_FILE_OFFER, MSG_FILE_ACCEPT, MSG_FILE_REJECT,
        MSG_BOARD_POST, MSG_STATUS_UPDATE, MSG_REACTION, MSG_PIN, MSG_EDIT, MSG_DELETE, MSG_RECEIPT, MSG_TYPING};
    if (!relayed.contains(type)) return;
    msg.insert("id", h->clientId);   // pošiljaoca određuje server, ne poruka

    if (type == MSG_BOARD_POST) {
        QJsonObject post = msg.value("post").toObject();
        post = {{"author", post.value("author").toString().left(64)}, {"text", post.value("text").toString().left(MaxBoardText)},
                {"timestamp", post.value("timestamp").toString().left(40)}};
        msg.insert("post", post);
        m_boardPosts.append(post);
        while (m_boardPosts.size() > MaxBoardPosts) m_boardPosts.removeFirst();
    }

    if (type == MSG_STATUS_UPDATE)
        h->info.insert("status", msg.value("status").toString(h->info.value("status").toString()));

    const QString target = msg.value("target_id").toString();
    if (!target.isEmpty()) {
        for (Handle *c : std::as_const(m_clients)) {
            if (c->clientId == target) { sendTo(c, msg); break; }
        }
        return;
    }
    if (type == MSG_PRIVATE) return;   // privatna poruka bez primaoca ne sme svima
    broadcast(msg, h);
    if (type == MSG_CHAT) sendTo(h, {{"type", MSG_ACK}, {"message_id", msg.value("message_id")}});
}

void ChatServer::broadcast(const QJsonObject &msg, Handle *exclude) {
    for (Handle *c : std::as_const(m_clients))
        if (c != exclude && !c->clientId.isEmpty()) sendTo(c, msg);
}

void ChatServer::sendTo(Handle *h, const QJsonObject &msg) { h->sock->write(toLine(msg)); }

void ChatServer::onDisconnected(Handle *h) {
    if (!m_clients.contains(h)) return;
    m_clients.removeAll(h);
    if (!h->clientId.isEmpty()) {
        broadcast({{"type", MSG_BYE}, {"id", h->clientId}}, h);
        emit clientDisconnected(h->clientId);
        emit logMessage(QStringLiteral("Diskonekcija: %1").arg(h->info.value("nickname").toString(h->clientId)));
    }
    h->sock->deleteLater();
    delete h;
}

} // namespace bc
