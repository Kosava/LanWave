// Zajedničko za mrežne testove: ključevi, server sa pozivnicom i sirove TLS veze.
#pragma once
#include <QtTest>
#include <QJsonDocument>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTemporaryDir>

#include "config/Constants.h"
#include "core/ChatServer.h"
#include "core/FileTransfer.h"
#include "core/P2PNetwork.h"
#include "core/ServerClientNetwork.h"

using namespace bc;

inline QString testDir() {
    static QTemporaryDir d;
    return d.path();
}
// Isti naziv uvek daje isti ključ.
inline const Identity &who(const QString &name) {
    static QHash<QString, Identity> all;
    auto it = all.find(name);
    if (it == all.end()) it = all.insert(name, Identity::load(testDir() + "/" + name + ".pem"));
    return it.value();
}
inline QString idOf(const QString &name) { return who(name).id(); }

inline int freePort() {
    QTcpServer probe;
    return probe.listen(QHostAddress::LocalHost, 0) ? probe.serverPort() : 0;
}

struct ServerDir { QTemporaryDir serverDir; };   // mora da postoji pre servera
struct TestServer : ServerDir, ChatServer {
    ServerAddress address;
    TestServer() : ChatServer(freePort(), serverDir.path()) { address = createInvite("127.0.0.1"); }
};

struct Client {
    UserManager um;
    ServerClientNetwork net;
    Client(const QString &name, const ServerAddress &a) : um(idOf(name)), net(&um, who(name), name, a) {}
    QString id() const { return net.clientId; }
};

inline int freeUdpPort() {
    QUdpSocket probe;
    return probe.bind(QHostAddress::AnyIPv4, 0) ? probe.localPort() : 0;
}

struct Peer2 {   // učesnik bez servera; svaki ima svoj port za pronalaženje
    int udp = freeUdpPort();
    UserManager um;
    P2PNetwork net;
    explicit Peer2(const QString &name) : um(idOf(name)), net(&um, who(name), name, "127.0.0.1", nullptr, udp) {}
    QString id() const { return net.clientId; }
};

// Veza bez logike programa, za slanje ispravnih i neispravnih bajtova.
struct Raw : QSslSocket {
    QByteArray got;
    Raw(const QString &name, int port, const QByteArray &proto = PROTO_CHAT, const QString &expected = QString()) {
        useIdentity(this, who(name), {proto}, expected);
        connect(this, &QSslSocket::readyRead, this, [this] { got += readAll(); });
        connectToHostEncrypted("127.0.0.1", quint16(port));
    }
    void say(const QJsonObject &o) { write(toLine(o)); }
    bool closed() const { return state() == QAbstractSocket::UnconnectedState; }
};
